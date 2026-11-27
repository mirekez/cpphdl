#pragma once

#include "include/cpphdl_graph.h"
#include "CppGraphEnvironment.h"
#include "CppGraphReachability.h"
#include "hls/AstClocked.h"
#include "synth/BlackBox.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/RecordLayout.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Basic/DiagnosticLex.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/Stack.h"
#include "clang/Lex/Lexer.h"
#include "clang/Sema/Sema.h"
#include "clang/Sema/Scope.h"
#include "clang/Tooling/Tooling.h"
#include "clang/Tooling/CompilationDatabase.h"
#include "llvm/Support/SaveAndRestore.h"
#include <memory>
#include <exception>
#include <chrono>
#include <cstdlib>
#include <numeric>

namespace cpphdl::cpp_graph {
using namespace clang;
using namespace cpphdl::graph;
using clang::Expr;
inline bool scheduledExport = false;
inline bool synthesisExport = false;
inline bool finalNativeGraph = false;

// This frontend consumes the ordinary C++ model, not the original RTL. Keep
// logical bit layout separate from C++ object layout: padding, proxy objects
// and function_ref closures are implementation details, not hardware wires.
class Lowering {
    struct Closure;
    struct Item {
        Value bits;
        std::string key;
        QualType type;
        Value offset = constant(0, 64);
        unsigned offsetStride = 1;
        unsigned offsetResidue = 0;
        unsigned extent = 0;
        unsigned selectedWidth = 0;
        Value rangeMask, rangeLow;
        bool bitSelection = false;
        std::shared_ptr<Closure> closure;
        std::optional<size_t> memory;
        Value memoryAddress;
        std::optional<Value> registerNext;
    };
    using Locals = std::map<const ValueDecl*, Item>;
    struct Closure { const LambdaExpr* expression; Item object; Locals locals; std::string scope; };
    ASTContext& context;
    Sema& sema;
    Graph graph;
    Item object;
    Locals locals;
    Environment cells;
    std::map<std::string, Value> originals, results;
    std::map<std::string, std::shared_ptr<Closure>> bindings;
    std::set<std::string> structuralConstants;
    std::map<std::string, Value> constantFields;
    std::set<std::string> activeConstantInitializers;
    std::map<std::string, Item> interfaceBindings;
    std::set<std::string> activeInterfaceReads;
    std::map<std::string, Value> registers;
    std::map<std::string, Value> blockingStates;
    std::map<std::string, const FieldDecl*> moduleFields;
    std::set<std::string> combinationalWrites;
    std::map<std::string, std::map<std::string, Value>> scheduledPorts;
    std::map<std::string, std::vector<size_t>> scheduledMemories;
    std::set<std::string> scheduledWork, scheduledStrobe;
    struct GetterReads {
        Environment fields;
        std::set<std::shared_ptr<const GetterReads>> producers;
        std::vector<MemoryAccess> guardedMemoryReads;
    };
    std::map<std::string, std::shared_ptr<GetterReads>> getterReads;
    Environment originalReadVersions;
    std::vector<std::string> activeGetters;
    std::vector<size_t> getterPathDepth;
    std::map<QualType, unsigned> widths;
    std::vector<std::string> stack;
    size_t firtoolMemoDepth = 0;
    bool reportProgress = std::getenv("CPPHDL_GRAPH_PROGRESS") != nullptr;
    unsigned progressCalls = 0;
    std::chrono::steady_clock::time_point lastProgress = std::chrono::steady_clock::now();
    void progress(const char* phase = nullptr) {
        if (!reportProgress || (!phase && (++progressCalls & 4095))) return;
        auto now = std::chrono::steady_clock::now();
        if (!phase && now - lastProgress < std::chrono::seconds(60)) return;
        lastProgress = now;
        llvm::errs() << "C++ graph progress: nodes=" << graph.nodes.size()
                     << " cells=" << cells.size() << " locals=" << localNames.size()
                     << " method=" << (stack.empty() ? "root" : stack.back());
        if (phase) llvm::errs() << " phase=" << phase;
        llvm::errs() << '\n';
    }
    unsigned serial = 0;
    unsigned functionSerialBegin = 0;
    unsigned oneClockSerial = 0, oneClockDepth = 0;
    unsigned oneClockSerialBegin = 0;
    std::vector<std::string> localNames;
    std::map<std::string, std::string> localDescriptions;
    void describeLocal(const std::string& key, const ValueDecl* declaration) {
        auto location = context.getSourceManager().getPresumedLoc(declaration->getLocation());
        if (location.isValid())
            localDescriptions[key] = declaration->getNameAsString() + " at " + location.getFilename() +
                ":" + std::to_string(location.getLine()) + " in " + (stack.empty() ? "root" : stack.back());
    }
    size_t peakLocals = 0;
    void trackLocal(const std::string& key) {
        if (std::find(localNames.begin(), localNames.end(), key) != localNames.end()) return;
        localNames.push_back(key);
        peakLocals = std::max(peakLocals, localNames.size());
    }
    void releaseLocals(size_t begin) {
        if (structural) return;
        while (localNames.size() > begin) {
            cells.erase(localNames.back()); originals.erase(localNames.back()); localNames.pop_back();
        }
    }
    bool structural = false;
    bool committing = false;
    bool working = false;
    bool allowEmptyValue = false;
    int activeProcess = -1;
    bool resetting = false;
    std::map<std::string, int> resetOwners;
    std::map<std::string, Value> resetValues;
    std::map<size_t, int> memoryOwners, memoryCommits, pendingReaders;
    std::set<int> asyncProcesses;
    std::map<std::string, int> nextOwners, commitOwners;
    std::map<std::string, std::set<int>> nextReaders;

    std::string processMethod(int process, bool strobe = false) const {
        return std::string(strobe ? "_strobe_" : "_work_") + (process % 2 ? "neg_" : "") + graph.clocks.at(process / 2).name;
    }
    std::string resetMethod(int process) const {
        return std::string(process % 2 ? "_reset_neg_" : "_reset_pos_") + graph.clocks.at(process / 2).name;
    }
    void claim(std::map<std::string, int>& owners, const std::string& key) {
        auto [entry, fresh] = owners.emplace(key, activeProcess);
        if (!fresh && entry->second != activeProcess)
            fail("multiple clock/edge owners for " + key + ": " + processMethod(entry->second) + " and " + processMethod(activeProcess));
    }
    std::vector<std::pair<Value, bool>> effectPath;
    Value previousEffect;
    unsigned effectCount = 0;
    std::set<std::string> effectfulResults;
    std::set<std::string> committed;
    std::map<std::string, size_t> memories;
    std::set<size_t> appliedMemories;
    std::set<std::string> memoryGetters;
    std::set<const CXXRecordDecl*> validatedModules;
    std::set<const FieldDecl*> ownedModulePointers;
    std::set<const Stmt*> firtoolMemoStatements;
    std::set<std::string> annotatedInstances;
    struct NetWrites { std::string key; std::vector<unsigned> counts; };
    std::vector<NetWrites> netWrites;
    std::vector<std::string> producerStorage;
    // Exit predicates are relative to entry into a statement. In particular,
    // break belongs to the nearest loop/switch, whereas return crosses both.
    struct Flow {
        Value normal{1}, breaks{0}, continues{0}, returns{0};
        std::optional<Item> result;
    };

    [[noreturn]] void fail(const std::string& message, const Stmt* statement = nullptr) {
        std::string location;
        if (statement) location = " at " + statement->getBeginLoc().printToString(context.getSourceManager());
        for (const auto& entry : stack) location += "\n  in " + entry;
        throw std::runtime_error(message + location);
    }
    void checkCallDepth() {
        // Firtool memo getters represent hardware data dependencies. Long
        // decoder mux chains should not consume the ordinary C++ call budget.
        if (stack.size() - firtoolMemoDepth > 256) fail("C++ call nesting limit");
        if (firtoolMemoDepth > 4096) fail("firtool combinational dependency nesting limit");
    }
    QualType clean(QualType type) { return type.getNonReferenceType().getUnqualifiedType().getCanonicalType(); }
    std::string declarationName(const NamedDecl* declaration) {
        // Builtin recognition needs declaration identity, not printed NTTP
        // values. Printing CVA6's nested configuration objects is enormous.
        std::string result = declaration->getNameAsString();
        for (auto scope = declaration->getDeclContext(); scope && !scope->isTranslationUnit(); scope = scope->getParent())
            if (auto named = dyn_cast<NamedDecl>(scope); named && !named->getName().empty())
                result = named->getNameAsString() + "::" + result;
        return result;
    }
    const ClassTemplateSpecializationDecl* specialization(QualType type) {
        return dyn_cast_or_null<ClassTemplateSpecializationDecl>(clean(type)->getAsCXXRecordDecl());
    }
    std::string templateName(QualType type) {
        auto record = specialization(type);
        return record ? declarationName(record->getSpecializedTemplate()) : "";
    }
    bool module(QualType type) {
        if (type.isNull()) return false;
        auto record = clean(type)->getAsCXXRecordDecl();
        if (!record || !record->hasDefinition()) return false;
        record = record->getDefinition();
        if (declarationName(record) == "cpphdl::Module") return true;
        for (const auto& base : record->bases()) if (module(base.getType())) return true;
        return false;
    }
    bool port(QualType type) { return templateName(type) == "cpphdl::function_ref"; }
    bool packedProxy(QualType type) { return !type.isNull() && templateName(type) == "cpphdl::detail::array_packed_ref"; }
    bool diagnosticString(QualType type) {
        if (type.isNull()) return false;
        auto name = templateName(type);
        if (name != "std::basic_string" && name != "std::__cxx11::basic_string") return false;
        const auto& arguments = specialization(type)->getTemplateArgs();
        if (arguments.size() != 3 || arguments[0].getKind() != TemplateArgument::Type ||
            clean(arguments[0].getAsType()) != context.CharTy) return false;
        for (unsigned index = 1; index < 3; ++index) {
            if (arguments[index].getKind() != TemplateArgument::Type) return false;
            auto policy = arguments[index].getAsType();
            if (templateName(policy) != (index == 1 ? "std::char_traits" : "std::allocator")) return false;
            const auto& parameters = specialization(policy)->getTemplateArgs();
            if (parameters.size() != 1 || parameters[0].getKind() != TemplateArgument::Type ||
                clean(parameters[0].getAsType()) != context.CharTy) return false;
        }
        return true;
    }
    bool interface(QualType type) {
        if (type.isNull()) return false;
        auto record = clean(type)->getAsCXXRecordDecl();
        if (!record || !record->hasDefinition()) return false;
        record = record->getDefinition();
        if (declarationName(record) == "cpphdl::Interface") return true;
        for (const auto& base : record->bases()) if (interface(base.getType())) return true;
        return false;
    }
    bool packedArray(QualType type) {
        return templateName(type) == "cpphdl::array" &&
            specialization(type)->getTemplateArgs()[2].getAsIntegral().getBoolValue();
    }
    std::optional<unsigned> integerWrapperWidth(QualType type) {
        if (templateName(type) == "cpphdl::u")
            return specialization(type)->getTemplateArgs()[0].getAsIntegral().getLimitedValue();
        auto record = clean(type)->getAsCXXRecordDecl();
        if (!record) return {};
        static const std::map<std::string, unsigned> wrappers{
            {"cpphdl::u1", 8}, {"cpphdl::u8", 8}, {"cpphdl::u16", 16},
            {"cpphdl::u32", 32}, {"cpphdl::u64", 64}, {"cpphdl::i8", 8},
            {"cpphdl::i16", 16}, {"cpphdl::i32", 32}, {"cpphdl::i64", 64}};
        auto found = wrappers.find(declarationName(record));
        return found == wrappers.end() ? std::optional<unsigned>{} : found->second;
    }
    QualType payload(QualType type) {
        auto name = templateName(type);
        if (name == "cpphdl::function_ref" || name == "cpphdl::reg")
            return specialization(type)->getTemplateArgs()[0].getAsType();
        return clean(type);
    }
    bool constantHardwareType(QualType type) {
        if (clean(type)->isIntegerType() || clean(type)->isEnumeralType() || integerWrapperWidth(type).has_value()) return true;
        auto name = templateName(type);
        if (name == "cpphdl::logic") return true;
        if (name == "cpphdl::array" || name == "std::array")
            return constantHardwareType(specialization(type)->getTemplateArgs()[name == "cpphdl::array" ? 1 : 0].getAsType());
        return false;
    }
    bool containsHierarchy(QualType type) {
        if (type.isNull()) return false;
        if (port(type)) return true;
        type = payload(type);
        if (module(type) || interface(type)) return true;
        auto name = templateName(type);
        if (name == "cpphdl::array") return containsHierarchy(specialization(type)->getTemplateArgs()[1].getAsType());
        if (name == "std::array") return containsHierarchy(specialization(type)->getTemplateArgs()[0].getAsType());
        if (auto array = context.getAsConstantArrayType(type)) return containsHierarchy(array->getElementType());
        return false;
    }
    bool containsClocked(QualType type, std::set<const CXXRecordDecl*>& visited) {
        type = clean(type);
        if (auto array = context.getAsConstantArrayType(type))
            return containsClocked(array->getElementType(), visited);
        auto name = templateName(type);
        if (name == "cpphdl::array" || name == "std::array")
            return containsClocked(specialization(type)->getTemplateArgs()[name == "cpphdl::array" ? 1 : 0].getAsType(), visited);
        if (!module(type)) return false;
        auto record = type->getAsCXXRecordDecl()->getDefinition();
        if (!visited.insert(record).second) return false;
        if (hls::isClocked(record)) return true;
        for (const auto& base : record->bases())
            if (containsClocked(base.getType(), visited)) return true;
        for (const auto* member : record->fields())
            if (containsClocked(member->getType(), visited)) return true;
        return false;
    }
    bool containsMemory(QualType type) {
        type = clean(type);
        const auto name = templateName(type);
        if (name == "cpphdl::memory") return true;
        if (auto array = context.getAsConstantArrayType(type)) return containsMemory(array->getElementType());
        if (name == "cpphdl::array" || name == "std::array")
            return containsMemory(specialization(type)->getTemplateArgs()[name == "cpphdl::array" ? 1 : 0].getAsType());
        return false;
    }
    bool containsOpaqueCall(const Stmt* statement, std::set<const FunctionDecl*>& visited) {
        if (!statement) return false;
        if (auto call = dyn_cast<CallExpr>(statement)) if (auto function = call->getDirectCallee()) {
            for (auto* attr : function->specific_attrs<AnnotateAttr>())
                if (attr->getAnnotation().starts_with("CPPHDL_BLACKBOX=")) return true;
            if (function->isConstexpr() && visited.insert(function->getCanonicalDecl()).second &&
                containsOpaqueCall(function->getBody(), visited)) return true;
        }
        for (auto child : statement->children()) if (containsOpaqueCall(child, visited)) return true;
        return false;
    }
    std::optional<uint64_t> evaluated(const Expr* expression) {
        Expr::EvalResult result;
        if (!expression || expression->isValueDependent() || expression->isInstantiationDependent()) return {};
        if (expression->EvaluateAsInt(result, context) && !result.HasSideEffects && result.Val.isInt() &&
            result.Val.getInt().getBitWidth() <= 64) {
            std::set<const FunctionDecl*> visited;
            if (synthesisExport && containsOpaqueCall(expression, visited)) return {};
            return result.Val.getInt().getLimitedValue();
        }
        return {};
    }
    void instantiate(const FunctionDecl* declaration) {
        // External host functions have no template body to instantiate. Reject
        // them explicitly rather than asking Clang to instantiate a null pattern.
        // Lowering requests each reachable body itself. Recursive instantiation
        // also materializes pending std::function/runtime implementations that
        // graph primitives bypass; on CVA6 those unused ASTs cost over a GiB.
        if (!declaration->getBody() && declaration->getTemplateInstantiationPattern())
            sema.InstantiateFunctionDefinition(declaration->getLocation(), const_cast<FunctionDecl*>(declaration), false, false, true);
        if (!declaration->getBody()) fail("missing instantiated C++ body: " + declaration->getQualifiedNameAsString());
    }
    void validateModule(QualType type) {
        auto record = clean(type)->getAsCXXRecordDecl();
        if (!validatedModules.insert(record).second) return;
        // Clocked's C++ body is a transaction reference. Its scheduled RTL has
        // different state/latency and must not be replaced by this body.
        if (hls::isClocked(record)) {
                if (scheduledExport) return;
                else fail("HLS Clocked requires the scheduled HLS graph; use --synth --top RTL_MODULE instead of lowering its native transaction reference");
        }
        for (const auto& base : record->bases()) if (module(base.getType())) validateModule(base.getType());
        for (auto constructor : record->ctors()) if (constructor->isUserProvided() && constructor->isDefaultConstructor()) {
            // We check constructors, but never execute them. Instantiating an
            // empty template constructor also instantiates every child object's
            // initialization, which is unnecessary for graph elaboration.
            auto definition = constructor;
            if (!definition->getBody()) {
                if (auto pattern = dyn_cast_or_null<CXXConstructorDecl>(constructor->getTemplateInstantiationPattern()))
                    definition = pattern;
            }
            instantiate(definition);
            auto body = dyn_cast<CompoundStmt>(definition->getBody());
            if (!body) fail("missing module constructor body");
            // firtool emits owned child instances as pointer fields allocated
            // once by the constructor. These are static hierarchy, not runtime
            // allocation. Accept only that exact shape; never skip arbitrary
            // constructor effects or infer aliases between child instances.
            std::set<const FieldDecl*> allocated;
            for (auto statement : body->body()) {
                auto expression = dyn_cast<Expr>(statement);
                auto assignment = expression ? dyn_cast<BinaryOperator>(expression->IgnoreImplicit()) : nullptr;
                auto destination = assignment && assignment->getOpcode() == BO_Assign
                    ? dyn_cast<MemberExpr>(assignment->getLHS()->IgnoreParenImpCasts()) : nullptr;
                auto member = destination ? dyn_cast<FieldDecl>(destination->getMemberDecl()) : nullptr;
                auto allocation = assignment ? dyn_cast<CXXNewExpr>(assignment->getRHS()->IgnoreParenImpCasts()) : nullptr;
                auto construction = allocation ? allocation->getConstructExpr() : nullptr;
                if (!member || !isa<CXXThisExpr>(destination->getBase()->IgnoreParenImpCasts()) ||
                    !member->getType()->isPointerType() || !module(member->getType()->getPointeeType()) ||
                    member->hasInClassInitializer() || !allocation || allocation->isArray() ||
                    allocation->getNumPlacementArgs() || isa<CXXMethodDecl>(allocation->getOperatorNew()) ||
                    !construction || construction->getNumArgs() ||
                    !context.hasSameType(member->getType()->getPointeeType(), allocation->getAllocatedType()) ||
                    !allocated.insert(member).second)
                    fail("nonempty module constructor unsupported: expected unique child allocation", statement);
            }
            for (auto member : record->fields())
                if (member->getType()->isPointerType() && module(member->getType()->getPointeeType()) && !allocated.count(member))
                    fail("module pointer is not initialized by a unique child allocation: " + member->getNameAsString());
            ownedModulePointers.insert(allocated.begin(), allocated.end());
            for (auto initializer : definition->inits()) if (initializer->isWritten()) fail("explicit module initialization unsupported");
        }
        for (auto candidate : record->methods()) {
            auto name = candidate->getNameAsString();
            if (name.starts_with("_work_") || name.starts_with("_strobe_") || name.starts_with("_reset_")) {
                bool declared = false;
                for (size_t process = 0; process < graph.clocks.size() * 2; ++process)
                    declared |= name == processMethod(process) || name == processMethod(process, true) || name == resetMethod(process);
                if (declared) continue;
                instantiate(candidate);
                auto body = dyn_cast<CompoundStmt>(candidate->getBody());
                if (!body || !body->body_empty()) fail("named-clock, reset-event or negative-phase C++ lifecycle unsupported", candidate->getBody());
            }
        }
    }
    bool nativeRecordLayout(const CXXRecordDecl* record) {
        if (!record || !record->isStandardLayout() || record->getNumBases()) return false;
        for (auto method : record->methods())
            if (method->getNameAsString() == "_size_bits") return false;
        return true;
    }
    unsigned width(QualType type) {
        type = clean(type);
        if (auto found = widths.find(type); found != widths.end()) return found->second;
        if (type->isBooleanType()) return 1;
        if (type->isIntegerType() || type->isEnumeralType()) return context.getTypeSize(type);
        if (!synthesisExport && type->isRealFloatingType() &&
            (context.getTypeSize(type) == 32 || context.getTypeSize(type) == 64)) return context.getTypeSize(type);
        if (auto array = context.getAsConstantArrayType(type); array && array->getSize() == 0) return 0;
        if (type->isPointerType()) return width(type->getPointeeType());
        if (auto count = integerWrapperWidth(type)) return *count;
        auto name = templateName(type);
        auto spec = specialization(type);
        unsigned result = 0;
        if (name == "cpphdl::logic" || name == "cpphdl::logic_bits") result = spec->getTemplateArgs()[0].getAsIntegral().getLimitedValue();
        else if (name == "cpphdl::detail::array_packed_ref") {
            // A proxy is the selected element value, not its pointer-bearing
            // C++ object layout or the width of the enclosing packed bank.
            result = spec->getTemplateArgs()[2].getAsIntegral().getLimitedValue();
        }
        else if (name == "cpphdl::cat") {
            for (const auto& argument : spec->getTemplateArgs()[0].pack_elements()) result += argument.getAsIntegral().getLimitedValue();
        }
        else if (name == "cpphdl::reg" || name == "cpphdl::function_ref") result = width(payload(type));
        else if (name == "cpphdl::array") result = spec->getTemplateArgs()[0].getAsIntegral().getLimitedValue() * width(spec->getTemplateArgs()[1].getAsType());
        else if (name == "cpphdl::memory_row") result = memoryRowWidth(type);
        else if (name == "std::array") result = spec->getTemplateArgs()[1].getAsIntegral().getLimitedValue() * width(spec->getTemplateArgs()[0].getAsType());
        else if (auto array = context.getAsConstantArrayType(type)) result = array->getSize().getLimitedValue() * width(array->getElementType());
        else if (auto record = type->getAsCXXRecordDecl()) {
            for (auto method : record->methods()) if (method->getNameAsString() == "_size_bits") {
                instantiate(method);
                auto saved = object;
                object.type = type;
                auto returned = invoke(method, object, {});
                result = integer(returned);
                object = saved;
                break;
            }
            if (!result && nativeRecordLayout(record)) {
                for (auto field : record->fields()) {
                    if (field->getType()->isPointerType() || field->getType()->isReferenceType())
                        fail("unsupported native graph record field: " + field->getNameAsString());
                    if (auto array = context.getAsConstantArrayType(field->getType()); array && array->getSize() == 0)
                        continue;
                    width(field->getType());
                }
                result = context.getTypeSize(type);
            }
        }
        if (!result || result > 1048576) fail("unsupported C++ hardware type: " + type.getAsString());
        widths[type] = result;
        return result;
    }
    unsigned valueWidth(QualType type) {
        // Empty concat operands and scalar conversions may consume temporary
        // logic<0> values. Never relax width() for addressable storage/ports.
        if (allowEmptyValue && templateName(type) == "cpphdl::logic" &&
            specialization(type)->getTemplateArgs()[0].getAsIntegral() == 0)
            return 0;
        return width(type);
    }
    Item value(Value bits, QualType type = {}) { Item result; result.bits = std::move(bits); result.type = type; return result; }
    unsigned memoryRowWidth(QualType type) {
        auto spec = specialization(type);
        auto element = spec->getTemplateArgs()[0].getAsType();
        auto count = spec->getTemplateArgs()[1].getAsIntegral().getLimitedValue();
        auto bits = width(element);
        // A scalar row has no inter-element padding to traverse. Its high C++
        // padding bits are not HDL state; multi-element rows still need exact strides.
        if ((templateName(element) != "cpphdl::logic" && !integerWrapperWidth(element)) ||
            (count != 1 && context.getTypeSize(element) != bits))
            fail("C++ memory requires unpadded logic elements");
        if (!count || count > 1048576 / bits) fail("unsupported C++ memory row width");
        return count * bits;
    }
    size_t memoryId(const Item& item) {
        if (item.key.empty() || item.key.starts_with("$")) fail("C++ memory must be module storage");
        if (auto found = memories.find(item.key); found != memories.end()) return found->second;
        auto depth = specialization(item.type)->getTemplateArgs()[2].getAsIntegral().getLimitedValue();
        if (!depth) fail("zero-depth C++ memory unsupported");
        auto index = graph.memories.size();
        graph.memories.push_back({item.key, memoryRowWidth(item.type), depth});
        memories[item.key] = index;
        return index;
    }
    Value executionGuard(size_t begin = 0) {
        Value enabled{1};
        for (size_t index = begin; index < effectPath.size(); ++index) {
            const auto& [condition, positive] = effectPath[index];
            enabled = graph.binary("and", enabled, positive ? condition : graph.unary("not", condition), 1);
        }
        return enabled;
    }
    void guardedMemoryRead(size_t identity, const Value& address, const Value& localGuard = Value{1}) {
        if (resetting) fail("asynchronous reset cannot access memory");
        if (structural || committing) fail("C++ memory access outside evaluation");
        graph.memoryAccesses.push_back({identity, address,
            graph.binary("and", executionGuard(), localGuard, 1), working,
            working && activeProcess >= 0 ? activeProcess / 2 : -1,
            working && activeProcess >= 0 && bool(activeProcess % 2)});
        // Cache data independently of bounds validation. A getter's guard is
        // relative to its entry: reusing it under a different caller branch
        // must check that branch, without rebuilding the entire producer cone.
        for (size_t index = 0; index < activeGetters.size(); ++index) {
            auto guard = graph.binary("and", executionGuard(getterPathDepth[index]), localGuard, 1);
            auto& accesses = getterReads.at(activeGetters[index])->guardedMemoryReads;
            auto found = std::find_if(accesses.begin(), accesses.end(), [&](const auto& access) {
                return access.memory == identity && access.address == address;
            });
            // A shared RAM read needs one validity condition: any path that
            // executes it. Keeping one record per caller path recreates the
            // exponential producer tree in validation metadata instead.
            if (found == accesses.end())
                accesses.push_back({identity, address, std::move(guard), false});
            else
                found->enabled = graph.binary("or", found->enabled, guard, 1);
        }
    }
    Item memoryRow(Item base, Item index, QualType type, bool pending) {
        if (resetting) fail("asynchronous reset cannot access memory");
        if (structural || committing) fail("C++ memory access outside evaluation");
        if (pending && !working) fail("pending C++ memory read requires a work transaction");
        auto identity = memoryId(base);
        auto address = resize(read(index), 64);
        auto count = graph.memories[identity].width;
        if (pending && activeProcess >= 0) {
            auto [entry, fresh] = pendingReaders.emplace(identity, activeProcess);
            if (!fresh && entry->second != activeProcess) fail("cross-clock pending memory read");
        }
        // Committed RAM is immutable during one work transaction. A bounded
        // read can reuse its getter cone. Replay unchecked bounds guards on
        // cache hits; pending-row forwarding still needs the write history.
        uint64_t maximumAddress = 0;
        auto resolvedAddress = graph.resolved(address);
        for (unsigned bit = 0; bit < resolvedAddress.size(); ++bit)
            if (resolvedAddress[bit] != 0) maximumAddress |= uint64_t(1) << bit;
        if (maximumAddress >= graph.memories[identity].depth)
            guardedMemoryRead(identity, address);
        else
            graph.memoryAccesses.push_back({identity, address, executionGuard(), working,
                working && activeProcess >= 0 ? activeProcess / 2 : -1,
                working && activeProcess >= 0 && bool(activeProcess % 2)});
        if (pending)
            for (const auto& getter : activeGetters) memoryGetters.insert(getter);
        Value bits;
        for (unsigned offset = 0; offset < count; offset += 64) {
            auto part = graph.add("memory_read", std::min(64u, count - offset), address,
                                  constant(identity, 64), constant(offset / 64, 64));
            bits.insert(bits.end(), part.begin(), part.end());
        }
        // pending() forwards queued whole rows in program order; ordinary
        // operator[] reads always see committed storage, even after a write.
        if (pending) for (const auto& write : graph.memoryWrites) if (write.memory == identity &&
            (activeProcess < 0 || (write.clock == activeProcess / 2 && write.falling == bool(activeProcess % 2)))) {
            auto match = graph.binary("and", write.enabled, graph.binary("eq", address, write.address, 1), 1);
            bits = graph.mux(match, write.data, bits);
        }
        Item result; result.key = "$memoryrow" + std::to_string(++serial); result.type = type;
        result.memory = identity; result.memoryAddress = address;
        originals[result.key] = bits; cells.set(result.key, bits); trackLocal(result.key);
        return result;
    }
    void queueMemory(const Item& row) {
        if (!working || structural || committing || !producerStorage.empty())
            fail("C++ memory write requires a work transaction outside combinational getters");
        if (!row.memory) fail("C++ memory row lost its destination");
        if (activeProcess >= 0) {
            auto [entry, fresh] = memoryOwners.emplace(*row.memory, activeProcess);
            if (!fresh && entry->second != activeProcess) fail("multiple clock/edge writers for memory");
        }
        graph.memoryWrites.push_back({*row.memory, row.memoryAddress, read(row), executionGuard(),
            activeProcess < 0 ? -1 : activeProcess / 2, activeProcess >= 0 && bool(activeProcess % 2)});
        ++effectCount;
    }
    uint64_t packedOffset(QualType type, const FieldDecl* field) {
        auto record = clean(type)->getAsCXXRecordDecl();
        if ((templateName(type) == "cpphdl::u" || integerWrapperWidth(type)) && field->getNameAsString() == "value") return 0;
        if (packedArray(type) && field->getNameAsString() == "data") return 0;
        // Handwritten RTL structs have C++ field layout; hdlcpp records carry
        // explicit logical offsets, which must retain their stricter checks.
        if (nativeRecordLayout(record))
            return context.getASTRecordLayout(record).getFieldOffset(field->getFieldIndex());
        for (auto declaration : record->decls()) if (auto variable = dyn_cast<VarDecl>(declaration))
            if (variable->getNameAsString() == "__hdlcpp_offset_" + field->getNameAsString()) {
                if (!variable->getInit()) sema.InstantiateVariableDefinition(variable->getLocation(), variable, true);
                if (auto offset = evaluated(variable->getInit())) return *offset;
            }
        fail("missing packed field metadata: " + field->getNameAsString() + " in " + type.getAsString());
    }
    unsigned fieldWidth(const FieldDecl* field) {
        return field->isBitField() ? field->getBitWidthValue() : width(field->getType());
    }
    Item constantObject(const APValue& constantValue, QualType type) {
        if (constantValue.isFloat()) {
            auto integer = constantValue.getFloat().bitcastToAPInt();
            Value bits(width(type), 0);
            for (unsigned bit = 0; bit < bits.size(); ++bit) bits[bit] = integer[bit];
            return value(bits, type);
        }
        if (constantValue.isInt()) {
            const auto& integer = constantValue.getInt();
            Value bits(width(type), 0);
            for (unsigned bit = 0; bit < bits.size(); ++bit)
                bits[bit] = bit < integer.getBitWidth() ? integer[bit] : integer.isSigned() && integer.isNegative();
            return value(bits, type);
        }
        if (constantValue.isArray()) {
            auto array = context.getAsConstantArrayType(type);
            if (!array) fail("unsupported C++ constant array: " + type.getAsString());
            Value bits;
            for (unsigned index = 0; index < constantValue.getArraySize(); ++index) {
                const auto& element = index < constantValue.getArrayInitializedElts() ?
                    constantValue.getArrayInitializedElt(index) : constantValue.getArrayFiller();
                auto part = constantObject(element, array->getElementType()).bits;
                bits.insert(bits.end(), part.begin(), part.end());
            }
            if (bits.size() != width(type)) fail("constant array size mismatch");
            return value(bits, type);
        }
        if (constantValue.isUnion()) {
            Value result(width(type), 0);
            if (auto member = constantValue.getUnionField()) {
                auto part = resize(constantObject(constantValue.getUnionValue(), member->getType()).bits,
                                   fieldWidth(member));
                auto offset = packedOffset(type, member);
                if (offset > result.size() || part.size() > result.size() - offset)
                    fail("constant union field out of bounds: " + member->getNameAsString());
                std::copy(part.begin(), part.end(), result.begin() + offset);
            }
            return value(result, type);
        }
        if (constantValue.isStruct()) {
            auto record = clean(type)->getAsCXXRecordDecl();
            auto name = templateName(type);
            bool storageWrapper = name == "cpphdl::logic" || name == "cpphdl::u" || name == "cpphdl::array" ||
                name == "std::array" || integerWrapperWidth(type).has_value();
            Value result(width(type), 0);
            std::vector<bool> covered(result.size(), false);
            unsigned index = 0;
            for (auto member : record->fields()) {
                auto part = constantObject(constantValue.getStructField(index++), member->getType()).bits;
                if (storageWrapper) {
                    if (index != 1 || constantValue.getStructNumFields() != 1 || part.size() < result.size())
                        fail("unsupported C++ constant storage: " + type.getAsString());
                    return value(resize(part, result.size()), type);
                }
                part = resize(part, fieldWidth(member));
                auto offset = packedOffset(type, member);
                if (offset > result.size() || part.size() > result.size() - offset)
                    fail("constant packed field out of bounds: " + member->getNameAsString());
                for (unsigned bit = 0; bit < part.size(); ++bit) {
                    if (covered[offset + bit]) fail("overlapping constant packed fields");
                    result[offset + bit] = part[bit]; covered[offset + bit] = true;
                }
            }
            if (record->getNumBases() || (!nativeRecordLayout(record) &&
                std::find(covered.begin(), covered.end(), false) != covered.end()))
                fail("incomplete constant packed layout: " + type.getAsString());
            return value(result, type);
        }
        fail("unsupported C++ constant object: " + type.getAsString());
    }
    Value initial(const Item& item) {
        if (!originals.count(item.key)) {
            if (item.key.ends_with("._next")) {
                auto state = registers.find(item.key.substr(0, item.key.size() - 6));
                if (state != registers.end()) return originals[item.key] = state->second;
            }
            auto count = item.extent ? item.extent : width(item.type);
            bool state = templateName(item.type) == "cpphdl::reg" && !item.key.starts_with("$");
            if (const char* trace = std::getenv("CPPHDL_GRAPH_TRACE_LOCAL"); trace && item.key == trace) {
                llvm::errs() << "C++ graph local: " << item.key << " type=" << item.type.getAsString() << '\n';
                for (const auto& frame : stack) llvm::errs() << "  in " << frame << '\n';
            }
            auto name = item.key;
            if (localDescriptions.count(item.key)) name += " (" + localDescriptions.at(item.key) + ")";
            originals[item.key] = graph.wire(count, name, state ? "state" : "wire");
            if (item.key.starts_with("$")) trackLocal(item.key);
            if (state) registers[item.key] = originals[item.key];
        }
        return originals.at(item.key);
    }
    Value read(Item item) {
        if (diagnosticString(item.type)) fail("observable C++ string unsupported: " + item.key);
        if (activeProcess >= 0 && !item.key.starts_with("$") && item.key.ends_with("._next")) {
            auto key = item.key.substr(0, item.key.size() - 6);
            nextReaders[key].insert(activeProcess);
            if (nextOwners.count(key) && nextOwners.at(key) != activeProcess)
                fail("cross-clock next-state read: " + key);
        }
        if (item.closure) return read(invokeClosure(item.closure));
        if (!item.rangeMask.empty()) {
            auto mask = std::move(item.rangeMask); item.rangeMask.clear();
            auto selected = graph.binary("and", read(item), mask, mask.size());
            if (mask.size() > 64) return wideShiftRight(std::move(selected), item.rangeLow);
            return graph.binary("shr", selected, item.rangeLow, mask.size());
        }
        if (item.key.empty()) return item.bits;
        if (port(item.type)) {
            if (auto it = interfaceBindings.find(item.key); it != interfaceBindings.end()) {
                if (!activeInterfaceReads.insert(item.key).second) fail("cyclic interface binding: " + item.key);
                auto result = read(it->second);
                activeInterfaceReads.erase(item.key);
                return result;
            }
            if (bindings.count(item.key)) return read(boundPort(item));
        }
        auto source = cells.count(item.key) ? cells.at(item.key) : initial(item);
        bool nextState = item.key.ends_with("._next") && registers.count(item.key.substr(0, item.key.size() - 6));
        if ((moduleFields.count(item.key) || nextState) && !activeGetters.empty()) {
            auto current = cells.lookup(item.key);
            if (!current && !originalReadVersions.count(item.key)) originalReadVersions.set(item.key, source);
            auto version = current ? *current : *originalReadVersions.lookup(item.key);
            getterReads.at(activeGetters.back())->fields.setShared(item.key, version);
        }
        unsigned count = item.selectedWidth ? item.selectedWidth : width(item.type);
        if (auto offset = number(graph.resolved(item.offset))) return slice(source, *offset, count);
        // hdlcpp keeps indexing as a packed access. Do not explode it into a
        // comparison and mux for every possible bit position: native words
        // shift directly, and wider values use the existing barrel lowering.
        auto valid = selectionValid(item, source.size(), count);
        return graph.mux(valid, indexedRead(source, item.offset, count), Value(count, 0));
    }
    Value indexedRead(const Value& source, const Value& offset, unsigned count) {
        // A wide native read is a word gather, not a barrel-shifter circuit.
        // Keep the source block intact until emission; RTL/scheduled export
        // retains the ordinary graph operations for its existing gate mapper.
        if (finalNativeGraph && source.size() > 64 && count <= 64)
            return graph.add("word_slice", count, source, offset);
        return graph.binary("shr", source, offset, count);
    }
    Value selectionValid(const Item& item, unsigned extent, unsigned count) {
        if (count > extent) return {0};
        auto valid = graph.binary("lt", item.offset, constant(extent - count + 1, 64), 1);
        // Nested array/field accesses retain their reachable-offset lattice,
        // including overflowed offsets; invalid full slices still read zero.
        if (item.offsetStride > 1)
            valid = graph.binary("and", valid,
                graph.binary("eq", graph.binary("mod", item.offset, constant(item.offsetStride, 64), 64),
                             constant(item.offsetResidue, 64), 1), 1);
        return valid;
    }
    void addOffset(Item& item, const Value& amount, unsigned dynamicStride = 1) {
        auto base = number(graph.resolved(item.offset));
        if (auto fixed = number(graph.resolved(amount))) {
            if (!base) item.offsetResidue = (item.offsetResidue + *fixed) % item.offsetStride;
        } else {
            // Array element stride and field width are independent. Preserve
            // reachable offsets through nested indexing and member selection;
            // stepping by the selected width silently loses unaligned fields.
            item.offsetStride = base ? dynamicStride : std::gcd(item.offsetStride, dynamicStride);
            item.offsetResidue = (base ? *base : item.offsetResidue) % item.offsetStride;
        }
        item.offset = graph.binary("add", item.offset, amount, 64);
    }
    uint64_t integer(Item item) {
        auto known = number(graph.resolved(read(item)));
        if (!known) fail("expected a static C++ value");
        return *known;
    }
    Item nextRegister(Item item) {
        auto type = payload(item.type);
        if (item.key.empty()) {
            if (!item.registerNext) fail("C++ register temporary has no next-state value");
            return value(*item.registerNext, type);
        }
        initial(item);
        if (!item.extent) item.extent = width(type);
        item.key += "._next"; item.type = type;
        return item;
    }
    Item cast(Item item, QualType type) {
        auto bits = read(item);
        bool fromFloat = !item.type.isNull() && clean(item.type)->isRealFloatingType();
        bool toFloat = clean(type)->isRealFloatingType();
        if (fromFloat || toFloat) {
            if (synthesisExport) fail("floating-point primitives are native-graph only");
            if (clean(type)->isBooleanType()) bits = graph.unary("any", slice(bits, 0, bits.size()-1));
            else if (fromFloat && toFloat) {
                if (bits.size() != width(type)) bits = graph.add("fp_cast", width(type), bits);
            }
            else if (fromFloat && clean(type)->isIntegralOrEnumerationType())
                bits = graph.add(clean(type)->isSignedIntegerOrEnumerationType() ? "fp_to_signed" : "fp_to_unsigned", width(type), bits);
            else if (toFloat && clean(item.type)->isIntegralOrEnumerationType())
                bits = graph.add(clean(item.type)->isSignedIntegerOrEnumerationType() ? "fp_from_signed" : "fp_from_unsigned", width(type), bits);
            else fail("unsupported floating-point C++ cast");
        }
        else if (clean(type)->isBooleanType()) bits = graph.unary("any", bits);
        else bits = resize(bits, valueWidth(type), !item.type.isNull() && clean(item.type)->isSignedIntegerOrEnumerationType());
        auto result = value(bits, type);
        // A reg copy owns both its current payload and its pending payload.
        // Freeze them before local initialization or a by-value call can write
        // either source. Only module-owned storage is clocked graph state.
        if (templateName(type) == "cpphdl::reg" && templateName(item.type) == "cpphdl::reg")
            result.registerNext = read(nextRegister(item));
        if (templateName(type) == "cpphdl::memory_row") {
            result.memory = item.memory; result.memoryAddress = item.memoryAddress;
        }
        return result;
    }
    Item boundPort(const Item& portItem) {
        auto result = invokeClosure(bindings.at(portItem.key));
        auto type = payload(portItem.type);
        if (context.hasSameType(clean(result.type), clean(type)) && containsHierarchy(type)) return result;
        // function_ref<A> converts value-returning bindings to A. Do this
        // before selecting primitives (e.g. logic::bits), not just on write.
        // Pointer-backed bindings already return their pointee Item; retain
        // its reference/storage metadata when it has the declared value type.
        if (context.hasSameType(clean(result.type), clean(type)) &&
            read(result).size() == width(type)) return result;
        return cast(result, type);
    }
    Value wideShiftRight(Value bits, const Value& amount) {
        // Only the >64-bit slice path calls this. Constant shifts are wiring;
        // mux() splits each barrel stage into native nodes of at most 64 bits.
        const unsigned count = bits.size();
        for (unsigned shift = 1, bit = 0; shift < count; shift <<= 1, ++bit)
            bits = graph.mux(slice(amount, bit, 1), slice(bits, shift, count), bits);
        // Do not alias oversized offsets by ignoring their upper bits.
        return graph.mux(graph.binary("lt", amount, constant(count, 64), 1), bits, Value(count, 0));
    }
    Value wideShiftLeft(Value bits, const Value& amount) {
        const unsigned count = bits.size();
        // The wide path uses wiring plus word-sized muxes, not wide arithmetic.
        for (unsigned shift = 1, bit = 0; shift < count; shift <<= 1, ++bit)
            bits = graph.mux(slice(amount, bit, 1), slice(bits, -int64_t(shift), count), bits);
        return graph.mux(graph.binary("lt", amount, constant(count, 64), 1), bits, Value(count, 0));
    }
    Value wideSliceMask(unsigned count, const Value& high, const Value& low) {
        auto valid = graph.binary("and", graph.binary("lt", high, constant(count, 64), 1),
            graph.unary("not", graph.binary("lt", high, low, 1)), 1);
        auto padding = graph.binary("sub", constant(count - 1, 64), high, 64);
        auto mask = graph.binary("and", wideShiftRight(Value(count, 1), padding),
                                 wideShiftLeft(Value(count, 1), low), count);
        return graph.mux(valid, mask, Value(count, 0));
    }
    Value wideSliceRead(Value source, const Value& high, const Value& low) {
        const unsigned count = source.size();
        auto valid = graph.binary("and", graph.binary("lt", high, constant(count, 64), 1),
            graph.unary("not", graph.binary("lt", high, low, 1)), 1);
        auto last = graph.binary("sub", high, low, 64);
        auto padding = graph.binary("sub", constant(count - 1, 64), last, 64);
        auto mask = wideShiftRight(Value(count, 1), padding);
        auto selected = wideShiftRight(std::move(source), low);
        return graph.mux(valid, graph.binary("and", selected, mask, count), Value(count, 0));
    }
    void write(Item target, Item source, bool resetCurrent = false) {
        if (source.closure) {
            if (!structural || target.key.empty() || !port(target.type)) fail("closure assignment outside structural port binding");
            bindings[target.key] = source.closure;
            interfaceBindings.erase(target.key);
            return;
        }
        if (structural && port(target.type) && port(source.type) && !source.key.empty()) {
            // function_ref copies the current callable, not its evaluated value.
            if (bindings.count(source.key)) {
                bindings[target.key] = bindings.at(source.key);
                interfaceBindings.erase(target.key);
            }
            else {
                auto copied = interfaceBindings.count(source.key) ? interfaceBindings.at(source.key) : source;
                bindings.erase(target.key);
                interfaceBindings[target.key] = copied;
            }
            return;
        }
        if (target.key.empty()) fail("assignment to non-addressable C++ value");
        if (oneClockDepth && !(target.key.starts_with("$local") &&
            std::stoul(target.key.substr(6)) > oneClockSerialBegin))
            fail("CPPHDL_ONE_CLOCK requires a pure combinational function: writes " + target.key);
        if (activeProcess >= 0 && !target.key.starts_with("$") && target.key.ends_with("._next")) {
            if (!working) fail("next-state assignment outside clock work method");
            claim(resetting ? resetOwners : nextOwners, target.key.substr(0, target.key.size() - 6));
        }
        if (!target.rangeMask.empty()) {
            for (const auto& net : netWrites) if (net.key == target.key) fail("dynamic destination in concurrent C++ net");
            auto mask = std::move(target.rangeMask); target.rangeMask.clear();
            auto incoming = resize(read(source), mask.size(),
                !source.type.isNull() && clean(source.type)->isSignedIntegerOrEnumerationType());
            incoming = mask.size() > 64 ? wideShiftLeft(std::move(incoming), target.rangeLow) :
                graph.binary("shl", incoming, target.rangeLow, mask.size());
            auto kept = graph.binary("and", read(target), graph.unary("not", mask), mask.size());
            write(target, value(graph.binary("or", kept, graph.binary("and", incoming, mask, mask.size()), mask.size())));
            return;
        }
        if (!producerStorage.empty() && !target.key.starts_with("$") && target.key != producerStorage.back())
            fail("combinational getter mutates another field: " + target.key);
        if (!resetCurrent && ((templateName(target.type) == "cpphdl::reg" && !target.key.starts_with("$")) || registers.count(target.key)))
            fail("direct current-state C++ mutation unsupported: " + target.key);
        if (templateName(target.type) == "cpphdl::reg" && templateName(source.type) == "cpphdl::reg")
            write(nextRegister(target), value(read(nextRegister(source)), payload(target.type)));
        if (moduleFields.count(target.key) && !resetCurrent) {
            if (structural) {
                auto incoming = read(cast(source, target.type));
                if (std::any_of(incoming.begin(), incoming.end(), [](Bit bit) { return bit > 1; }))
                    fail("nonconstant structural C++ configuration: " + target.key);
                structuralConstants.insert(target.key);
                cells.set(target.key, std::move(incoming));
                return;
            }
            if (structuralConstants.count(target.key))
                fail("write to structural C++ configuration outside _assign: " + target.key);
            if (working && producerStorage.empty()) {
                if (!graph.clocks.empty()) fail("multiclock persistent state must use cpphdl::reg: " + target.key);
                if (combinationalWrites.count(target.key)) fail("mixed work/combinational C++ writes: " + target.key);
                if (moduleFields.at(target.key)->hasInClassInitializer()) fail("initialized C++ work storage unsupported: " + target.key);
                if (!blockingStates.count(target.key)) {
                    // Blocking writes in _work are retained transaction state,
                    // not undriven combinational scratch. SSA reads within the
                    // transaction see writes immediately; outputs settle after commit.
                    auto previous = initial(target);
                    auto state = graph.wire(previous.size(), target.key, "state");
                    graph.connect(previous, state);
                    originals[target.key] = state;
                    originalReadVersions.erase(target.key);
                    blockingStates[target.key] = state;
                }
            } else if (!structural && !committing) {
                if (blockingStates.count(target.key)) fail("mixed work/combinational C++ writes: " + target.key);
                combinationalWrites.insert(target.key);
            } else fail("module storage write outside C++ work/getter: " + target.key);
        }
        auto incoming = target.bitSelection ? resize(read(source), 1) :
            target.selectedWidth ? resize(read(source), target.selectedWidth,
                !source.type.isNull() && clean(source.type)->isSignedIntegerOrEnumerationType()) :
            read(cast(source, target.type));
        auto previous = cells.count(target.key) ? cells.at(target.key) : initial(target);
        auto offset = number(graph.resolved(target.offset));
        if (offset) {
            if (*offset > previous.size() || incoming.size() > previous.size() - *offset)
                fail("C++ write out of bounds: " + target.key + " offset=" + std::to_string(*offset) +
                     " width=" + std::to_string(incoming.size()) + " storage=" + std::to_string(previous.size()));
            for (auto& net : netWrites) if (net.key == target.key)
                for (unsigned index = 0; index < incoming.size(); ++index)
                    if (graph.resolve(incoming[index]) != graph.resolve(previous[*offset + index])) ++net.counts[*offset + index];
            std::copy(incoming.begin(), incoming.end(), previous.begin() + *offset);
        } else {
            for (const auto& net : netWrites) if (net.key == target.key) fail("dynamic destination in concurrent C++ net");
            if (previous.size() > 64 && target.offsetStride > 1) {
                // Sparse bank/field writes already have one mux per reachable
                // lane. A whole-bank shifted mask would inflate their work.
                for (unsigned start = target.offsetResidue; start + incoming.size() <= previous.size(); start += target.offsetStride) {
                    auto replacement = graph.mux(graph.binary("eq", target.offset, constant(start, 64), 1), incoming, slice(previous, start, incoming.size()));
                    std::copy(replacement.begin(), replacement.end(), previous.begin() + start);
                }
                cells.set(target.key, std::move(previous));
                return;
            }
            auto extent = previous.size();
            auto valid = selectionValid(target, extent, incoming.size());
            auto shifted = [&](Value bits) {
                bits = resize(bits, extent);
                return extent > 64 ? wideShiftLeft(std::move(bits), target.offset)
                                   : graph.binary("shl", bits, target.offset, extent);
            };
            // Preserve one masked insertion instead of per-destination-bit
            // muxes. The full-slice guard makes invalid writes a no-op and
            // keeps ordered overlapping writes in their existing SSA order.
            auto mask = shifted(Value(incoming.size(), 1));
            auto replacement = graph.binary("or", graph.binary("and", previous, graph.unary("not", mask), extent),
                                            shifted(incoming), extent);
            previous = graph.mux(valid, replacement, previous);
        }
        cells.set(target.key, std::move(previous));
    }
    void merge(const Value& condition, const Environment& before,
               const Environment& yes, const Environment& no) {
        auto keys = yes.changedKeys(before);
        auto noKeys = no.changedKeys(before);
        keys.insert(noKeys.begin(), noKeys.end());
        cells = before;
        for (const auto& key : keys) {
            auto yesValue = yes.lookup(key), noValue = no.lookup(key);
            if (!yesValue && !noValue) { cells.erase(key); continue; }
            if (yesValue && noValue && *yesValue == *noValue) {
                cells.setShared(key, *yesValue);
                continue;
            }
            const auto& fallback = before.count(key) ? before.at(key) : originals.at(key);
            const auto& yesBits = yes.count(key) ? yes.at(key) : fallback;
            const auto& noBits = no.count(key) ? no.at(key) : fallback;
            if (yesBits.size() != noBits.size())
                fail("branch merge width mismatch for " + key + ": " + std::to_string(yesBits.size()) + " / " + std::to_string(noBits.size()));
            cells.set(key, graph.mux(condition, yes.count(key) ? yes.at(key) : fallback, no.count(key) ? no.at(key) : fallback));
        }
    }
    Item field(Item base, const ValueDecl* declaration) {
        auto name = declaration->getNameAsString();
        if (auto variable = dyn_cast<VarDecl>(declaration)) {
            if (auto known = evaluated(variable->getInit())) return value(constant(*known, width(variable->getType())), variable->getType());
            if (variable->hasInit()) return expr(variable->getInit());
        }
        auto member = dyn_cast<FieldDecl>(declaration);
        if (!member) fail("unsupported member " + name);
        if (module(base.type) || interface(base.type)) {
            if (module(base.type)) validateModule(base.type);
            Item result; result.key = base.key + "." + name; result.type = member->getType();
            moduleFields[result.key] = member;
            if (result.type->isPointerType() && module(result.type->getPointeeType())) {
                if (!ownedModulePointers.count(member)) fail("unowned module pointer: " + name);
                result.type = result.type->getPointeeType();
            }
            if (templateName(result.type) == "cpphdl::reg" && member->hasInClassInitializer()) {
                if (!member->getInClassInitializer() &&
                    sema.BuildCXXDefaultInitExpr(member->getLocation(), const_cast<FieldDecl*>(member)).isInvalid())
                    fail("cannot instantiate C++ register initializer");
                auto initializer = member->getInClassInitializer()->IgnoreImplicit();
                auto construction = dyn_cast<CXXConstructExpr>(initializer);
                auto list = dyn_cast<InitListExpr>(initializer);
                if (list && list->getSyntacticForm()) list = list->getSyntacticForm();
                bool valueInitialized = list && list->getNumInits() == 0;
                if (!valueInitialized && (!construction || construction->getNumArgs()))
                    fail("initialized C++ register unsupported");
            }
            if (templateName(result.type) == "cpphdl::memory" && member->hasInClassInitializer()) fail("initialized C++ memory unsupported");
            if (result.type.isConstQualified() && constantHardwareType(result.type) && member->hasInClassInitializer()) {
                if (!constantFields.count(result.key)) {
                    if (!activeConstantInitializers.insert(result.key).second)
                        fail("cyclic C++ constant initializer: " + result.key);
                    if (!member->getInClassInitializer() &&
                        sema.BuildCXXDefaultInitExpr(member->getLocation(), const_cast<FieldDecl*>(member)).isInvalid())
                        fail("cannot instantiate C++ constant initializer: " + result.key);
                    auto saved = object; object = base;
                    auto bits = graph.resolved(read(cast(expr(member->getInClassInitializer()), result.type)));
                    object = saved;
                    if (std::any_of(bits.begin(), bits.end(), [](Bit bit) { return bit > 1; }))
                        fail("nonconstant C++ constant initializer: " + result.key);
                    // Only immutable hardware values become constants. Mutable
                    // initializers are not implicit reset or complete-write proofs.
                    constantFields[result.key] = std::move(bits);
                    activeConstantInitializers.erase(result.key);
                }
                return value(constantFields.at(result.key), result.type);
            }
            if (port(result.type) && !bindings.count(result.key) && !interfaceBindings.count(result.key) && member->hasInClassInitializer()) {
                if (!member->getInClassInitializer() &&
                    sema.BuildCXXDefaultInitExpr(member->getLocation(), const_cast<FieldDecl*>(member)).isInvalid())
                    fail("cannot instantiate C++ port initializer");
                auto saved = object; object = base;
                auto initializer = expr(member->getInClassInitializer());
                object = saved;
                if (initializer.closure) bindings[result.key] = initializer.closure;
                else if (port(initializer.type) && !initializer.key.empty()) {
                    if (bindings.count(initializer.key)) bindings[result.key] = bindings.at(initializer.key);
                    else interfaceBindings[result.key] = interfaceBindings.count(initializer.key)
                        ? interfaceBindings.at(initializer.key) : initializer;
                }
                else fail("non-closure port initializer: " + result.key);
            }
            return result;
        }
        if (name == "_next" && templateName(base.type) == "cpphdl::reg") {
            return nextRegister(base);
        }
        auto record = payload(base.type)->getAsCXXRecordDecl();
        if (templateName(base.type) == "cpphdl::reg" && !base.key.empty()) initial(base);
        if (!record) fail("field of non-record");
        auto offset = packedOffset(payload(base.type), member);
        if (base.key.empty()) return value(slice(read(base), offset, fieldWidth(member)), member->getType());
        if (!base.extent) base.extent = width(base.type);
        addOffset(base, constant(offset, 64));
        base.type = member->getType();
        base.selectedWidth = member->isBitField() ? fieldWidth(member) : 0;
        return base;
    }
    Item index(Item base, Item indexValue, QualType resultType) {
        auto sourceType = payload(base.type);
        if (templateName(base.type) == "cpphdl::reg" && !base.key.empty()) initial(base);
        auto name = templateName(sourceType);
        if (name == "cpphdl::memory") return memoryRow(base, indexValue, resultType, false);
        unsigned count = 0, elementWidth = 1;
        QualType elementType = context.BoolTy;
        if (name == "cpphdl::array") {
            auto spec = specialization(sourceType);
            count = spec->getTemplateArgs()[0].getAsIntegral().getLimitedValue();
            elementType = spec->getTemplateArgs()[1].getAsType();
        } else if (name == "cpphdl::memory_row") {
            auto spec = specialization(sourceType);
            count = spec->getTemplateArgs()[1].getAsIntegral().getLimitedValue();
            elementType = spec->getTemplateArgs()[0].getAsType();
        } else if (name == "std::array") {
            auto spec = specialization(sourceType);
            count = spec->getTemplateArgs()[1].getAsIntegral().getLimitedValue();
            elementType = spec->getTemplateArgs()[0].getAsType();
        } else if (auto array = context.getAsConstantArrayType(sourceType)) {
            count = array->getSize().getLimitedValue(); elementType = array->getElementType();
        } else if (name == "cpphdl::logic" || name == "cpphdl::cat" || integerWrapperWidth(sourceType)) { count = width(sourceType); base.bitSelection = true; }
        else fail("unsupported C++ indexing: " + sourceType.getAsString());
        // Static module/interface and RAM-bank arrays identify separate resources,
        // not packed values containing their host pointers or implementation state.
        if (containsHierarchy(elementType) || containsMemory(elementType)) {
            base.key += "[" + std::to_string(integer(indexValue)) + "]";
            base.type = elementType;
            return base;
        }
        elementWidth = width(elementType);
        auto offset = graph.binary("mul", resize(read(indexValue), 64), constant(elementWidth, 64), 64);
        if (base.key.empty()) {
            auto source = read(base);
            if (auto known = number(graph.resolved(offset))) return value(slice(source, *known, elementWidth), elementType);
            auto valid = graph.binary("lt", read(indexValue), constant(count, 64), 1);
            auto selected = indexedRead(source, offset, elementWidth);
            return value(graph.mux(valid, selected, Value(elementWidth, 0)), elementType);
        }
        if (!base.extent) base.extent = count * elementWidth;
        addOffset(base, offset, elementWidth);
        base.type = elementType;
        return base;
    }
    Item binary(std::string op, Item left, Item right, QualType type) {
        auto lhs = read(left), rhs = read(right);
        unsigned count = width(type);
        if (!left.type.isNull() && clean(left.type)->isRealFloatingType()) {
            if (synthesisExport || right.type.isNull() || !clean(right.type)->isRealFloatingType() || lhs.size() != rhs.size())
                fail("unsupported floating-point C++ operands");
            static const std::map<std::string, std::string> names{{"+","fp_add"},{"-","fp_sub"},{"*","fp_mul"},{"/","fp_div"},
                {"==","fp_eq"},{"!=","fp_ne"},{"<","fp_lt"},{"<=","fp_le"},{">","fp_gt"},{">=","fp_ge"}};
            if (!names.count(op)) fail("unsupported floating-point operator " + op);
            return value(graph.add(names.at(op), count, lhs, rhs), type);
        }
        if (op == "&&" || op == "||") return value(graph.binary(op == "&&" ? "and" : "or", graph.unary("any", lhs), graph.unary("any", rhs), 1), type);
        bool invert = op == "!=" || op == ">=" || op == "<=";
        if (op == ">" || op == "<=") { std::swap(lhs, rhs); op = "<"; }
        if (op == ">=") op = "<";
        if (op == "!=") op = "==";
        static const std::map<std::string, std::string> names{{"+","add"},{"-","sub"},{"*","mul"},{"/","div"},{"%","mod"},{"&","and"},{"|","or"},{"^","xor"},{"<<","shl"},{">>","shr"},{"==","eq"},{"<","lt"}};
        if (!names.count(op)) fail("unsupported C++ operator " + op);
        auto operation = names.at(op);
        bool sign = !left.type.isNull() && clean(left.type)->isSignedIntegerOrEnumerationType();
        if (sign && operation == "lt") operation = "slt";
        if (sign && operation == "shr") operation = "sar";
        if (sign && operation == "div") operation = "sdiv";
        if (sign && operation == "mod") operation = "smod";
        auto result = graph.binary(operation, lhs, rhs, count);
        if (invert) result = graph.unary("not", result);
        return value(result, type);
    }
    void bindArguments(const FunctionDecl* function, const std::vector<Item>& arguments) {
        if (function->getNumParams() != arguments.size()) fail("missing C++ call argument");
        for (unsigned index = 0; index < arguments.size(); ++index) {
            auto parameter = function->getParamDecl(index);
            auto type = parameter->getType();
            if (!packedProxy(type) && (type->isReferenceType() || type->isPointerType() || arguments[index].closure)) locals[parameter] = arguments[index];
            else {
                Item local; local.key = "$local" + std::to_string(++serial); local.type = type;
                describeLocal(local.key, parameter);
                write(local, arguments[index]);
                local.memory = arguments[index].memory; local.memoryAddress = arguments[index].memoryAddress;
                locals[parameter] = local;
            }
        }
    }
    Item invokeClosure(std::shared_ptr<Closure> closure, const FunctionDecl* function = nullptr,
                       const std::vector<Item>& arguments = {}) {
        llvm::SaveAndRestore<std::string> scope(graph.currentScope, oneClockDepth ? graph.currentScope : closure->scope);
        if (!function) function = closure->expression->getCallOperator();
        instantiate(function);
        checkCallDepth();
        auto savedObject = object; auto savedLocals = locals;
        auto localBegin = localNames.size();
        llvm::SaveAndRestore functionLocals(functionSerialBegin, serial);
        object = closure->object; locals = closure->locals;
        bindArguments(function, arguments);
        stack.push_back("lambda");
        auto result = statement(function->getBody()).result;
        stack.pop_back();
        object = savedObject; locals = std::move(savedLocals);
        releaseLocals(localBegin);
        if (!result && !function->getReturnType()->isVoidType()) fail("port closure has no return");
        return result.value_or(Item{});
    }
    const FieldDecl* returnedMember(const Expr* expression) {
        if (!expression) return nullptr;
        expression = expression->IgnoreImplicit();
        if (auto assignment = dyn_cast<CXXOperatorCallExpr>(expression))
            if (assignment->getOperator() == OO_Equal && assignment->getNumArgs() == 2)
                expression = assignment->getArg(0)->IgnoreParenImpCasts();
        auto member = dyn_cast<MemberExpr>(expression);
        if (!member || !isa<CXXThisExpr>(member->getBase()->IgnoreParenImpCasts())) return nullptr;
        return dyn_cast<FieldDecl>(member->getMemberDecl());
    }
    bool recognizeFirtoolMemo(const FunctionDecl* function) {
        auto body = dyn_cast_or_null<CompoundStmt>(function->getBody());
        if (!body || body->size() != 3 || !function->param_empty() || !function->getReturnType()->isReferenceType()) return false;
        auto first = body->body_begin();
        auto guard = dyn_cast<IfStmt>(*first);
        auto update = dyn_cast<BinaryOperator>(*(first + 1));
        auto final = dyn_cast<ReturnStmt>(*(first + 2));
        if (!guard || guard->getElse() || guard->getInit() || guard->getConditionVariable() || !update || !final) return false;
        auto condition = dyn_cast<BinaryOperator>(guard->getCond()->IgnoreParenImpCasts());
        auto cached = dyn_cast<ReturnStmt>(guard->getThen());
        if (!condition || condition->getOpcode() != BO_EQ || !cached || update->getOpcode() != BO_Assign ||
            !cached->getRetValue() || !isa<MemberExpr>(cached->getRetValue()->IgnoreParenImpCasts())) return false;
        auto stamp = returnedMember(condition->getLHS());
        auto storage = returnedMember(cached->getRetValue());
        auto isClock = [](const Expr* e) {
            auto reference = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
            return reference && reference->getDecl()->getNameAsString() == "_system_clock";
        };
        auto assigned = dyn_cast<CXXOperatorCallExpr>(final->getRetValue()->IgnoreImplicit());
        if (!stamp || !storage || stamp->getNameAsString() != function->getNameAsString() + "_clock" ||
            storage->getNameAsString() != function->getNameAsString() + "_cache" ||
            !isClock(condition->getRHS()) || !isClock(update->getRHS()) ||
            returnedMember(update->getLHS()) != stamp || !assigned || assigned->getOperator() != OO_Equal ||
            returnedMember(final->getRetValue()) != storage) return false;
        firtoolMemoStatements.insert(*first);
        firtoolMemoStatements.insert(*(first + 1));
        return true;
    }
    const FieldDecl* returnedField(const FunctionDecl* function) {
        const FieldDecl* result = nullptr;
        bool valid = true;
        std::function<void(const Stmt*)> visit = [&](const Stmt* body) {
            if (!body) return;
            // A nested lambda's return belongs to its own call operator, not
            // to the enclosing cached getter's returned storage.
            if (isa<LambdaExpr>(body)) return;
            if (auto returned = dyn_cast<ReturnStmt>(body)) {
                auto expression = returned->getRetValue();
                auto field = returnedMember(expression);
                if (!field || (result && result != field)) valid = false;
                else result = field;
                return;
            }
            for (auto child : body->children()) visit(child);
        };
        visit(function->getBody());
        return valid ? result : nullptr;
    }
    bool staleGetter(const std::shared_ptr<const GetterReads>& reads) {
        std::vector<const GetterReads*> pending{reads.get()};
        std::set<const GetterReads*> visited;
        while (!pending.empty()) {
            auto currentReads = pending.back(); pending.pop_back();
            if (!visited.insert(currentReads).second) continue;
            for (const auto& [field, version] : currentReads->fields) {
                bool nextState = field.ends_with("._next") && registers.count(field.substr(0, field.size() - 6));
                if (!blockingStates.count(field) && !nextState) continue;
                const auto& current = cells.count(field) ? cells.at(field) : originals.at(field);
                if (graph.resolved(*version) != graph.resolved(current)) return true;
            }
            for (const auto& producer : currentReads->producers) pending.push_back(producer.get());
        }
        return false;
    }
    void inheritGetterReads(const std::string& key) {
        if (activeGetters.empty()) return;
        std::shared_ptr<const GetterReads> reads = getterReads.at(key);
        // Forward references to an active net see its current dependencies,
        // not a back-edge into a mutable record (which would create a cycle).
        if (std::find(activeGetters.begin(), activeGetters.end(), key) != activeGetters.end())
            reads = std::make_shared<GetterReads>(*reads);
        getterReads.at(activeGetters.back())->producers.insert(std::move(reads));
    }
    Item invoke(const FunctionDecl* function, Item receiver, std::vector<Item> arguments) {
        if (auto member = dyn_cast<CXXMethodDecl>(function); member && !member->isStatic() && receiver.key.empty()) {
            // Methods may mutate a temporary record (e.g. FloatWord{}.pack).
            // Give that object scoped storage without changing its bit layout.
            auto source = receiver;
            receiver.key = "$receiver" + std::to_string(++serial);
            write(receiver, source);
            trackLocal(receiver.key);
        }
        std::vector<std::string> annotations;
        for (auto* attr : function->specific_attrs<AnnotateAttr>()) annotations.push_back(attr->getAnnotation().str());
        if (auto box = synth::blackBoxSpec(annotations); box && synthesisExport) {
            auto* member = dyn_cast<CXXMethodDecl>(function);
            if ((member && !member->isStatic()) || function->isVariadic() || arguments.empty() ||
                arguments.size() != function->getNumParams() || !function->getReturnType()->isIntegerType() ||
                width(function->getReturnType()) > 64) fail("blackbox requires a free/static scalar integer function (up to 64 bits)");
            Value inputs;
            for (size_t i = 0; i < arguments.size(); ++i) {
                auto type = function->getParamDecl(i)->getType();
                if (!type->isIntegerType() || width(type) > 64) fail("blackbox arguments must be scalar integers up to 64 bits");
                auto arg = resize(resize(read(arguments[i]), width(type)), 64, type->isSignedIntegerType());
                inputs.insert(inputs.end(), arg.begin(), arg.end());
            }
            return value(graph.add("blackbox", width(function->getReturnType()), inputs,
                constant(box->delayPs, 64), {}, box->module), function->getReturnType());
        }
        if (scheduledExport && module(receiver.type) && hls::isClocked(clean(receiver.type)->getAsCXXRecordDecl())) {
            const auto name = function->getNameAsString();
            if (name == "_assign") {
                if (!structural) fail("Clocked _assign requires structural binding");
                if (scheduledPorts.count(receiver.key)) fail("repeated Clocked structural binding");
                auto savedScope = graph.currentScope;
                auto firstMemory = graph.memories.size();
                auto pins = hls::exportClockedGraph(context, sema, clean(receiver.type)->getAsCXXRecordDecl(), graph, receiver.key);
                for (size_t m = firstMemory; m < graph.memories.size(); ++m) scheduledMemories[receiver.key].push_back(m);
                graph.currentScope = savedScope;
                for (const auto& [pin,bits] : pins)
                    if (pin.starts_with("memory_out.") ? pin.ends_with("_in") : pin.ends_with("_out"))
                        cells.set(receiver.key + "." + pin, bits);
                scheduledPorts[receiver.key] = std::move(pins);
            } else if (name == "_work") {
                if (!working || graph.resolved(executionGuard()) != Value{1})
                    fail("scheduled Clocked work must be unconditional in the work phase");
                if (!scheduledPorts.count(receiver.key) || !scheduledWork.insert(receiver.key).second) fail("missing or repeated Clocked lifecycle binding");
                for (const auto& [pin,bits] : scheduledPorts.at(receiver.key)) {
                    if (pin == "reset") graph.connect(bits, read(arguments.at(0)));
                    else if (pin.starts_with("memory_out.") ? pin.ends_with("_out") : pin.ends_with("_in")) {
                        Item leaf = receiver;
                        size_t begin = 0;
                        do {
                            auto end = pin.find('.', begin);
                            auto part = pin.substr(begin, end == std::string::npos ? end : end - begin);
                            std::function<const FieldDecl*(const CXXRecordDecl*)> find = [&](const CXXRecordDecl* record) -> const FieldDecl* {
                                for (auto* f : record->fields()) if (f->getNameAsString() == part) return f;
                                for (const auto& base : record->bases())
                                    if (auto* f = find(base.getType()->getAsCXXRecordDecl())) return f;
                                return nullptr;
                            };
                            auto* member = find(clean(leaf.type)->getAsCXXRecordDecl());
                            if (!member) fail("missing Clocked input: " + pin);
                            leaf = field(leaf, member);
                            if (end == std::string::npos) break;
                            begin = end + 1;
                        } while (true);
                        graph.connect(bits, read(leaf));
                    }
                }
            } else if (name == "_strobe") {
                if (!committing || !scheduledStrobe.insert(receiver.key).second)
                    fail("scheduled Clocked strobe must occur once in the strobe phase");
                for (auto m : scheduledMemories[receiver.key]) appliedMemories.insert(m);
            }
            else fail("scheduled Clocked method must be a lifecycle call: " + name);
            return {};
        }
        llvm::SaveAndRestore<std::string> scope(graph.currentScope,
            module(receiver.type) && !oneClockDepth ? receiver.key : graph.currentScope);
        bool oneClock = false;
        for (const auto* attribute : function->specific_attrs<AnnotateAttr>())
            oneClock |= attribute->getAnnotation() == "CPPHDL_ONE_CLOCK";
        llvm::SaveAndRestore<unsigned> clockDepth(oneClockDepth, oneClockDepth + unsigned(oneClock));
        llvm::SaveAndRestore<unsigned> clockLocals(oneClockSerialBegin, oneClock ? serial : oneClockSerialBegin);
        if (oneClock) {
            if (oneClockDepth > 1) fail("nested CPPHDL_ONE_CLOCK functions are not supported");
            graph.currentScope += ".one_clock_" + function->getNameAsString() + "_" + std::to_string(++oneClockSerial);
            graph.attributes.push_back({graph.currentScope, "one_clock", "0"});
        }
        if (module(receiver.type) && annotatedInstances.insert(receiver.key).second) {
            auto record = clean(receiver.type)->getAsCXXRecordDecl();
            for (const auto* attribute : record->specific_attrs<AnnotateAttr>()) {
                auto text = attribute->getAnnotation().str();
                const std::string prefix = "CPPHDL_RETIMING=";
                if (text.starts_with(prefix)) graph.attributes.push_back({receiver.key, "retiming", text.substr(prefix.size())});
                const std::string boxPrefix = "CPPHDL_KEEP_BOX=";
                if (text.starts_with(boxPrefix)) graph.attributes.push_back({receiver.key, "keep_box", text.substr(boxPrefix.size())});
            }
        }
        if (module(receiver.type)) validateModule(receiver.type);
        instantiate(function);
        // An out-of-line body refers to its definition's parameter declarations,
        // not those of the earlier declaration used by the call expression.
        function = function->getDefinition();
        auto name = function->getNameAsString();
        if (activeProcess >= 0)
            for (size_t process = 0; process < graph.clocks.size() * 2; ++process)
                if ((name == processMethod(process) || name == processMethod(process, true) || name == resetMethod(process)) && int(process) != activeProcess)
                    fail("cross-clock lifecycle call: " + name);
        if (name.starts_with("_reset_") && !resetting) fail("reset handler called outside reset phase");
        std::string key = receiver.key + "::" + name;
        bool firtoolMemo = recognizeFirtoolMemo(function);
        auto returnStorage = function->getReturnType()->isReferenceType() ? returnedField(function) : nullptr;
        bool cache = isa<CXXMethodDecl>(function) && module(receiver.type) && function->param_empty() && returnStorage;
        bool refresh = false;
        if (cache && results.count(key)) {
            if (effectfulResults.count(key)) fail("repeated effectful C++ getter unsupported: " + key);
            // Pending-row forwarding depends on the current write history.
            // Committed reads are shared, with bounds guards replayed below.
            refresh = memoryGetters.count(key);
            // Share pure producers until an observed blocking-state version
            // changes. Rebuilding only those getters preserves sequential
            // visibility without duplicating the whole combinational graph.
            refresh |= staleGetter(getterReads.at(key));
            if (!refresh) {
                // Copy before replay: forward-reference getters may be active,
                // and recording a caller's access must not mutate this iteration.
                auto accesses = getterReads.at(key)->guardedMemoryReads;
                for (const auto& access : accesses)
                    guardedMemoryRead(access.memory, access.address, access.enabled);
                inheritGetterReads(key);
                return value(results.at(key), function->getReturnType());
            }
        }
        auto effectsBefore = effectCount;
        checkCallDepth();
        llvm::SaveAndRestore memoDepth(firtoolMemoDepth, firtoolMemoDepth + (firtoolMemo && cache));
        auto savedObject = object; auto savedLocals = locals;
        auto localBegin = localNames.size();
        llvm::SaveAndRestore functionLocals(functionSerialBegin, serial);
        object = receiver; locals.clear();
        bindArguments(function, arguments);
        Value output;
        if (cache) {
            output = graph.wire(width(function->getReturnType()), key); results[key] = output;
            // Store direct reads and shared producer snapshots, not a flattened
            // transitive map per ancestor. Flattening uses quadratic memory in
            // long producer chains. Replacing, rather than clearing, preserves
            // the dependency versions of parents that used an earlier result.
            getterReads[key] = std::make_shared<GetterReads>();
            auto storage = receiver.key + "." + returnStorage->getNameAsString();
            if (refresh && combinationalWrites.count(storage)) {
                // A new SSA version must not reconnect the old getter's net
                // aliases: earlier uses still describe the pre-write value.
                originals[storage] = graph.wire(width(returnStorage->getType()), storage);
                originalReadVersions.erase(storage);
                cells.erase(storage);
            }
        }
        bool concurrent = false;
        std::string storageName;
        if (cache && name.ends_with("_func")) {
            storageName = name.substr(0, name.size() - 5);
            auto record = clean(receiver.type)->getAsCXXRecordDecl();
            for (auto declaration : record->decls()) if (auto variable = dyn_cast<VarDecl>(declaration))
                if (variable->getNameAsString() == "__cpphdl_net_" + storageName) {
                    if (!variable->getInit()) sema.InstantiateVariableDefinition(variable->getLocation(), variable, true);
                    concurrent = evaluated(variable->getInit()).value_or(0) == 1;
                }
            if (concurrent) netWrites.push_back({receiver.key + "." + storageName, std::vector<unsigned>(output.size(), 0)});
        }
        stack.push_back(key);
        if (cache) {
            activeGetters.push_back(key);
            getterPathDepth.push_back(effectPath.size());
        }
        if (cache) producerStorage.push_back(receiver.key + "." + returnStorage->getNameAsString());
        auto result = statement(function->getBody()).result;
        if (oneClock && effectCount != effectsBefore) fail("CPPHDL_ONE_CLOCK requires a pure combinational function");
        if (cache) producerStorage.pop_back();
        if (concurrent) {
            auto net = std::move(netWrites.back()); netWrites.pop_back();
            if (std::any_of(net.counts.begin(), net.counts.end(), [](unsigned count) { return count > 1; }))
                fail("multiple effective writes to concurrent C++ net: " + net.key);
            // Only explicitly declared nets allow forward references. Complete,
            // single-driver writes and the backend's acyclic schedule are both
            // required; an ordinary imperative getter receives no such license.
            const auto& original = originals.at(net.key);
            const auto& final = cells.at(net.key);
            for (unsigned index = 0; index < net.counts.size(); ++index)
                if (net.counts[index]) graph.connect({original[index]}, {final[index]});
        }
        if (cache) {
            if (!result) fail("combinational C++ method has no return");
            graph.connect(output, read(cast(*result, function->getReturnType())));
            if (effectCount != effectsBefore) effectfulResults.insert(key);
            activeGetters.pop_back();
            getterPathDepth.pop_back();
            inheritGetterReads(key);
        }
        stack.pop_back(); object = savedObject; locals = std::move(savedLocals);
        releaseLocals(localBegin);
        if (cache) return value(output, function->getReturnType());
        return result.value_or(Item{});
    }
    Item expr(const Expr* expression) {
        progress();
        if (!expression) return {};
        if (!clang::isStackNearlyExhausted()) return exprImpl(expression);
        // Generated casts and producer calls can exhaust the host stack before
        // reaching our call-depth limit. Use Clang's split-stack mechanism;
        // propagate diagnostics on this thread rather than across its worker.
        Item result;
        std::exception_ptr error;
        sema.runWithSufficientStackSpace(expression->getExprLoc(), [&] {
            try { result = exprImpl(expression); }
            catch (...) { error = std::current_exception(); }
        });
        if (error) std::rethrow_exception(error);
        return result;
    }
    Item exprImpl(const Expr* expression) {
        // C++20 can reverse an overloaded comparison or rewrite != through ==.
        // Clang's semantic form retains the selected overload and negation.
        if (auto rewritten = dyn_cast<CXXRewrittenBinaryOperator>(expression))
            return expr(rewritten->getSemanticForm());
        if (auto wrapper = dyn_cast<ExprWithCleanups>(expression)) return expr(wrapper->getSubExpr());
        if (auto wrapper = dyn_cast<MaterializeTemporaryExpr>(expression)) return expr(wrapper->getSubExpr());
        if (auto wrapper = dyn_cast<CXXBindTemporaryExpr>(expression)) return expr(wrapper->getSubExpr());
        if (auto wrapper = dyn_cast<ParenExpr>(expression)) return expr(wrapper->getSubExpr());
        if (auto wrapper = dyn_cast<CXXDefaultArgExpr>(expression)) return expr(wrapper->getExpr());
        if (auto wrapper = dyn_cast<CXXDefaultInitExpr>(expression)) return expr(wrapper->getExpr());
        if (auto wrapper = dyn_cast<CXXStdInitializerListExpr>(expression)) return expr(wrapper->getSubExpr());
        if (auto lambda = dyn_cast<LambdaExpr>(expression)) {
            if (lambda->isMutable()) fail("mutable C++ lambda unsupported", expression);
            auto captured = locals;
            for (const auto& capture : lambda->captures())
                if (capture.capturesVariable() && capture.getCaptureKind() == LCK_ByCopy && captured.count(capture.getCapturedVar())) {
                    auto& item = captured.at(capture.getCapturedVar());
                    auto frozen = value(read(item), item.type);
                    if (templateName(item.type) == "cpphdl::reg") frozen.registerNext = read(nextRegister(item));
                    item = std::move(frozen);
                }
            Item result; result.closure = std::make_shared<Closure>(Closure{lambda, object, std::move(captured),
                !object.type.isNull() && module(object.type) ? object.key : graph.currentScope}); return result;
        }
        if (isa<CXXThisExpr>(expression)) return object;
        if (auto literal = dyn_cast<FloatingLiteral>(expression)) {
            APValue constant(literal->getValue());
            return constantObject(constant, expression->getType());
        }
        if (expression->getType()->isIntegralOrEnumerationType())
            if (auto known = evaluated(expression)) return value(constant(*known, width(expression->getType())), expression->getType());
        if (auto substitution = dyn_cast<SubstNonTypeTemplateParmExpr>(expression)) return expr(substitution->getReplacement());
        if (auto reference = dyn_cast<DeclRefExpr>(expression)) {
            if (locals.count(reference->getDecl())) return locals.at(reference->getDecl());
            if (auto parameter = dyn_cast<TemplateParamObjectDecl>(reference->getDecl())) return constantObject(parameter->getValue(), parameter->getType());
            if (auto known = evaluated(expression)) return value(constant(*known, width(expression->getType())), expression->getType());
            if (auto variable = dyn_cast<VarDecl>(reference->getDecl()); variable && variable->hasInit() && variable->isConstexpr()) {
                // Clang has already executed constexpr initializers. Serialize
                // their values using logical field offsets, not C++ padding or
                // a second interpreter for their generic helper lambdas.
                if (auto known = variable->evaluateValue()) return constantObject(*known, variable->getType());
                fail("unevaluated C++ constexpr object: " + variable->getNameAsString(), expression);
            }
            fail("unbound C++ declaration: " + reference->getDecl()->getNameAsString(), expression);
        }
        if (auto member = dyn_cast<MemberExpr>(expression)) return field(expr(member->getBase()), member->getMemberDecl());
        if (auto castExpr = dyn_cast<CastExpr>(expression)) {
            auto result = expr(castExpr->getSubExpr());
            if (castExpr->getCastKind() == CK_ToVoid) return {};
            // Decay preserves the backing array and its bounds. It is not a
            // value conversion to one pointee (including register arrays).
            if (castExpr->getCastKind() == CK_ArrayToPointerDecay) return result;
            if (castExpr->getCastKind() == CK_BitCast && castExpr->getType()->isPointerType()) return result;
            if (result.closure || castExpr->getCastKind() == CK_NoOp || castExpr->getCastKind() == CK_LValueToRValue || castExpr->getCastKind() == CK_DerivedToBase || castExpr->getCastKind() == CK_UncheckedDerivedToBase) return result;
            return cast(result, castExpr->getType());
        }
        if (auto construct = dyn_cast<CXXConstructExpr>(expression)) {
            if (templateName(construct->getType()) == "cpphdl::cat") {
                auto count = width(construct->getType()); // An all-empty concat is invalid.
                llvm::SaveAndRestore scope(allowEmptyValue, true);
                std::vector<Item> parts;
                // Evaluate in C++ braced-initializer order, even for empty
                // operands, then pack least-significant bits first.
                for (auto argument : construct->arguments()) parts.push_back(expr(argument));
                Value bits;
                bits.reserve(count);
                for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
                    // Reference arguments are read by cat's constructor, after
                    // all argument expressions have finished evaluating.
                    auto incoming = read(*part);
                    bits.insert(bits.end(), incoming.begin(), incoming.end());
                }
                return value(bits, construct->getType());
            }
            if (!construct->getNumArgs()) {
                auto result = value(Value(valueWidth(construct->getType()), 0), construct->getType());
                if (templateName(result.type) == "cpphdl::reg") result.registerNext = result.bits;
                return result;
            }
            auto result = expr(construct->getArg(0));
            if (packedProxy(construct->getType()) && construct->getNumArgs() != 1)
                fail("explicit packed-array proxy construction unsupported", construct);
            if (result.closure) return result;
            if (port(construct->getType()) && port(result.type)) return result;
            return cast(result, construct->getType());
        }
        if (auto known = evaluated(expression)) return value(constant(*known, width(expression->getType())), expression->getType());
        if (auto init = dyn_cast<InitListExpr>(expression)) {
            Value result(width(expression->getType()), 0);
            if (init->getNumInits()) {
                auto type = clean(expression->getType());
                if (context.getAsConstantArrayType(type) || templateName(type) == "std::array") {
                    unsigned offset = 0;
                    for (auto element : init->inits()) {
                        auto bits = read(expr(element));
                        if (offset + bits.size() > result.size()) fail("aggregate initializer too wide", expression);
                        std::copy(bits.begin(), bits.end(), result.begin() + offset); offset += bits.size();
                    }
                } else if (auto record = type->getAsCXXRecordDecl()) {
                    Item temporary; temporary.key = "$aggregate" + std::to_string(++serial); temporary.type = type;
                    originals[temporary.key] = result; cells.set(temporary.key, result);
                    trackLocal(temporary.key);
                    unsigned index = 0;
                    for (auto member : record->fields()) {
                        if (member->isUnnamedBitField()) continue;
                        if (record->isUnion() && member != init->getInitializedFieldInUnion()) continue;
                        if (index >= init->getNumInits()) break;
                        write(field(temporary, member), expr(init->getInit(index++)));
                    }
                    if (index != init->getNumInits()) fail("unsupported aggregate base initialization", expression);
                    result = read(temporary);
                } else fail("nonconstant aggregate initialization unsupported", expression);
            }
            return value(result, expression->getType());
        }
        if (isa<ImplicitValueInitExpr>(expression) || isa<CXXScalarValueInitExpr>(expression)) return value(Value(width(expression->getType()), 0), expression->getType());
        if (auto unary = dyn_cast<UnaryOperator>(expression)) {
            auto operand = expr(unary->getSubExpr());
            auto op = unary->getOpcode();
            if (op == UO_AddrOf || op == UO_Deref || op == UO_Plus) return operand;
            if (unary->isIncrementDecrementOp()) {
                auto old = value(read(operand), operand.type);
                auto next = binary(unary->isIncrementOp() ? "+" : "-", old, value(constant(1, width(operand.type)), operand.type), operand.type);
                write(operand, next); return unary->isPostfix() ? old : next;
            }
            if (op == UO_LNot) return value(graph.unary("not", graph.unary("any", read(operand))), expression->getType());
            if (op == UO_Not) return value(graph.unary("not", read(operand)), expression->getType());
            if (op == UO_Minus) {
                if (clean(expression->getType())->isRealFloatingType()) {
                    auto bits = read(operand);
                    auto sign = graph.unary("not", {bits.back()});
                    bits.back() = sign.front();
                    return value(bits, expression->getType());
                }
                return binary("-", value(Value(width(expression->getType()), 0), expression->getType()), operand, expression->getType());
            }
            fail("unsupported unary C++ operation", expression);
        }
        if (auto operation = dyn_cast<BinaryOperator>(expression)) {
            auto left = expr(operation->getLHS());
            if (operation->isLogicalOp()) {
                auto condition = graph.unary("any", read(left));
                bool conjunction = operation->getOpcode() == BO_LAnd;
                if (auto known = number(graph.resolved(condition))) {
                    if (bool(*known) != conjunction) return value(constant(*known, 1), operation->getType());
                    return value(graph.unary("any", read(expr(operation->getRHS()))), operation->getType());
                }
                auto before = cells;
                llvm::SaveAndRestore path(effectPath);
                effectPath.emplace_back(condition, conjunction);
                auto right = graph.unary("any", read(expr(operation->getRHS())));
                auto after = cells;
                merge(condition, before, conjunction ? after : before, conjunction ? before : after);
                return value(graph.binary(conjunction ? "and" : "or", condition, right, 1), operation->getType());
            }
            auto right = expr(operation->getRHS());
            if (operation->getOpcode() == BO_Comma) return right;
            auto op = operation->getOpcodeStr().str();
            if (operation->isAssignmentOp()) {
                if (operation->isCompoundAssignmentOp()) right = binary(op.substr(0, op.size()-1), left, right, operation->getType());
                write(left, right); return left;
            }
            return binary(op, left, right, operation->getType());
        }
        if (auto conditional = dyn_cast<ConditionalOperator>(expression)) {
            auto condition = graph.unary("any", read(expr(conditional->getCond())));
            if (auto known = number(graph.resolved(condition))) return expr(*known ? conditional->getTrueExpr() : conditional->getFalseExpr());
            auto before = cells;
            llvm::SaveAndRestore path(effectPath);
            effectPath.emplace_back(condition, true);
            auto yes = read(cast(expr(conditional->getTrueExpr()), expression->getType()));
            auto yesCells = cells; cells = before;
            effectPath.back().second = false;
            auto no = read(cast(expr(conditional->getFalseExpr()), expression->getType()));
            auto noCells = cells;
            merge(condition, before, yesCells, noCells);
            return value(graph.mux(condition, yes, no), expression->getType());
        }
        if (auto subscript = dyn_cast<ArraySubscriptExpr>(expression)) return index(expr(subscript->getBase()), expr(subscript->getIdx()), expression->getType());
        if (auto call = dyn_cast<CallExpr>(expression)) return callExpr(call);
        fail(std::string("unsupported C++ expression: ") + expression->getStmtClassName(), expression);
    }
    Item callExpr(const CallExpr* call) {
        auto function = call->getDirectCallee();
        if (!function) fail("indirect C++ call", call);
        std::string name = function->getNameAsString();
        if (auto method = dyn_cast<CXXMethodDecl>(function);
            method && diagnosticString(context.getRecordType(method->getParent())))
            fail("observable C++ string operation unsupported", call);
        // Evaluate constexpr hardware-value factories using Clang, including
        // initializer-list helpers. Their STL implementation is not hardware.
        if (function->isConstexpr() && !isa<CXXMethodDecl>(function) &&
            !function->getReturnType()->isReferenceType() && templateName(call->getType()) == "cpphdl::logic" &&
            specialization(call->getType())->getTemplateArgs()[0].getAsIntegral() != 0) {
            instantiate(function);
            std::set<const FunctionDecl*> visited;
            Expr::EvalResult constantResult;
            if ((!synthesisExport || !containsOpaqueCall(call, visited)) &&
                call->EvaluateAsConstantExpr(constantResult, context) && !constantResult.HasSideEffects)
                return constantObject(constantResult.Val, call->getType());
        }
        Item receiver;
        unsigned start = 0;
        if (auto member = dyn_cast<CXXMemberCallExpr>(call)) {
            auto source = member->getImplicitObjectArgument();
            bool emptyConversion = isa<CXXConversionDecl>(function) &&
                call->getType()->isIntegralOrEnumerationType() &&
                templateName(source->getType()) == "cpphdl::logic" &&
                specialization(source->getType())->getTemplateArgs()[0].getAsIntegral() == 0;
            // Evaluate the receiver normally, including replication operand
            // side effects. cast() then zero-extends the empty value; storage
            // still goes through the strict width() path in read()/initial().
            llvm::SaveAndRestore scope(allowEmptyValue, allowEmptyValue || emptyConversion);
            receiver = expr(source);
        }
        if (auto operation = dyn_cast<CXXOperatorCallExpr>(call)) {
            if (isa<CXXMethodDecl>(function)) { receiver = expr(call->getArg(0)); start = 1; }
            auto op = operation->getOperator();
            if (op == OO_Call && receiver.closure) {
                // Clang resolves generic helper specializations. Bind their
                // arguments like ordinary calls, retaining reference aliases;
                // closure objects themselves are not hardware port storage.
                std::vector<Item> arguments;
                for (unsigned index = 1; index < call->getNumArgs(); ++index) arguments.push_back(expr(call->getArg(index)));
                return invokeClosure(receiver.closure, function, arguments);
            }
            if (op == OO_Call && port(receiver.type)) {
                if (bindings.count(receiver.key)) return boundPort(receiver);
                return value(read(receiver), payload(receiver.type));
            }
            auto primitive = [&](QualType type) {
                if (type.isNull()) return false;
                auto name = templateName(type);
                return name == "cpphdl::logic" || name == "cpphdl::logic_bits" ||
                    name == "cpphdl::cat" || name == "cpphdl::u" || name == "cpphdl::reg" ||
                    name == "cpphdl::array" || name == "cpphdl::detail::array_packed_ref" || name == "std::array" ||
                    name == "cpphdl::memory" || name == "cpphdl::memory_row" || port(type) || integerWrapperWidth(type).has_value();
            };
            // User-defined value operators carry their own semantics (notably
            // floating-point records). Only framework operators are bit math.
            bool primitiveOperation = primitive(receiver.type);
            if (auto member = dyn_cast<CXXMethodDecl>(function))
                primitiveOperation |= primitive(context.getRecordType(member->getParent()));
            if (!start && call->getNumArgs()) primitiveOperation = primitive(call->getArg(0)->getType());
            if (op == OO_Subscript && primitiveOperation) return index(receiver, expr(call->getArg(start)), call->getType());
            if (op == OO_Equal && (primitiveOperation || function->isDefaulted())) {
                // Stored/by-value proxies snapshot reads, but writes also update
                // their original parent. Do not silently write just the snapshot.
                if (packedProxy(receiver.type)) fail("captured packed-array proxy mutation unsupported", call);
                auto source = expr(call->getArg(start));
                if (templateName(receiver.type) == "cpphdl::reg" &&
                    templateName(function->getParamDecl(0)->getType()) != "cpphdl::reg")
                    source = cast(source, payload(receiver.type));
                write(receiver, source);
                if (templateName(receiver.type) == "cpphdl::memory_row") queueMemory(receiver);
                return receiver;
            }
            // Native-width wrappers expose storage through unary operator&.
            // _ASSIGN_REG needs this alias, not the bitwise AND operation.
            if (op == OO_Amp && call->getNumArgs() == 1 && !receiver.type.isNull()
                && integerWrapperWidth(payload(receiver.type))) return receiver;
            // Clang uses the same operator kind for unary and binary +/-
            // (and &/*). Count AST arguments including the member receiver
            // before accessing a second operand. Free unary operators have
            // no receiver, so take their operand from argument zero instead.
            if (primitiveOperation && call->getNumArgs() == 1 &&
                (op == OO_Plus || op == OO_Minus || op == OO_Exclaim || op == OO_Tilde)) {
                auto operand = start ? receiver : expr(call->getArg(0));
                if (op == OO_Exclaim)
                    return value(graph.unary("not", graph.unary("any", read(operand))), call->getType());
                // For example, -cat<1,8> returns uint64_t, not a 9-bit value.
                operand = cast(operand, call->getType());
                if (op == OO_Plus) return operand;
                if (op == OO_Tilde) return value(graph.unary("not", read(operand)), call->getType());
                return binary("-", value(Value(width(call->getType()), 0), call->getType()), operand, call->getType());
            }
            if (primitiveOperation && call->getNumArgs() == 2 && (op == OO_Amp || op == OO_Pipe || op == OO_Caret || op == OO_Plus || op == OO_Minus || op == OO_Star || op == OO_Slash || op == OO_Percent || op == OO_LessLess || op == OO_GreaterGreater || op == OO_EqualEqual || op == OO_ExclaimEqual || op == OO_Less || op == OO_Greater || op == OO_LessEqual || op == OO_GreaterEqual)) {
                auto left = start ? receiver : expr(call->getArg(0));
                return binary(getOperatorSpelling(op), left, expr(call->getArg(1)), call->getType());
            }
        }
        if (isa<CXXConversionDecl>(function)) return cast(receiver, call->getType());
        std::vector<Item> arguments;
        for (unsigned index = start; index < call->getNumArgs(); ++index) arguments.push_back(expr(call->getArg(index)));
        auto qualified = declarationName(function);
        if (!synthesisExport && function->isExternC() && name == "memcpy" && arguments.size() == 3) {
            auto bytes = integer(arguments[2]);
            if (arguments[0].key.empty() || !bytes || bytes > width(arguments[0].type)/8 || bytes > width(arguments[1].type)/8)
                fail("native memcpy requires bounded addressable objects", call);
            auto destination = arguments[0];
            destination.selectedWidth = bytes*8;
            write(destination, value(slice(read(arguments[1]), 0, bytes*8)));
            return arguments[0];
        }
        if (!synthesisExport && (function->isExternC() || function->getBuiltinID()) && arguments.size() == 1 &&
            clean(arguments[0].type)->isRealFloatingType() && clean(call->getType())->isRealFloatingType()) {
            static const std::set<std::string> operations{"sqrt", "exp", "tanh", "log", "fabs"};
            std::string operation = name;
            if (operation.starts_with("__builtin_")) operation.erase(0, 10);
            if (operation.ends_with("f")) operation.pop_back();
            if (operations.count(operation))
                return value(graph.add("fp_" + operation, width(call->getType()), read(arguments[0])), call->getType());
        }
        if (qualified == "firtool_cpphdl::ashr" && arguments.size() == 2 &&
            firtoolHelper(function, "WS", "{ cpphdl :: logic < W > result = 0 ; size_t shift = static_cast < uint64_t > ( A ) ; bool sign = V . get ( W - 1 ) ; "
                "for ( size_t bit = 0 ; bit < W ; ++ bit ) result . set ( bit , bit + shift < W ? V . get ( bit + shift ) : sign ) ; return result ; } ")) {
            auto data = graph.resolved(read(arguments[0]));
            auto shift = graph.resolved(read(cast(arguments[1], context.UnsignedLongLongTy)));
            // The source helper adds each bit index using unsigned size_t.
            // Keep its C++ implementation when that addition could wrap.
            if (!data.empty() && maximumUnsigned(shift) <= ~uint64_t(0) - (data.size() - 1))
                return value(graph.binary("sar", data, shift, data.size()), call->getType());
        }
        if (qualified == "firtool_cpphdl::array_get" && arguments.size() == 2 && firtoolArrayLookup(function)) {
            auto params = function->getTemplateSpecializationArgs();
            if (params && params->size() == 3 &&
                (*params)[0].getKind() == TemplateArgument::Integral &&
                (*params)[1].getKind() == TemplateArgument::Integral) {
                auto rowWidth = (*params)[0].getAsIntegral().getLimitedValue();
                auto depth = (*params)[1].getAsIntegral().getLimitedValue();
                auto data = graph.resolved(read(arguments[0]));
                if (rowWidth && rowWidth <= 1048576 && depth && depth <= 1048576 / rowWidth &&
                    data.size() == rowWidth * depth && width(call->getType()) == rowWidth) {
                    auto address = graph.resolved(read(cast(arguments[1], context.UnsignedLongLongTy)));
                    // array_get multiplies its uint64_t index by rowWidth.
                    // Preserve wrapping multiplication for power-of-two rows.
                    // For other widths, retain the helper if overflow is possible
                    // (wrapping could select an unaligned slice of the ROM).
                    bool safe = !(rowWidth & (rowWidth - 1));
                    if (safe) {
                        unsigned shift = 0;
                        for (auto w = rowWidth; w > 1; w >>= 1) ++shift;
                        address = resize(slice(address, 0, 64 - shift), 64);
                    } else {
                        safe = maximumUnsigned(address) <= (~uint64_t(0) - (rowWidth - 1)) / rowWidth;
                    }
                    if (safe) {
                        if (std::all_of(data.begin(), data.end(), [](Bit bit) { return bit < 2; }))
                            return value(graph.constantArray(std::move(data), std::move(address), rowWidth), call->getType());
                        auto offset = graph.binary("mul", address, constant(rowWidth, 64), 64);
                        return value(graph.binary("shr", data, offset, rowWidth), call->getType());
                    }
                }
            }
        }
        if (!receiver.type.isNull() && templateName(receiver.type) == "cpphdl::memory") {
            if (name == "pending" && arguments.size() == 1)
                return memoryRow(receiver, arguments[0], call->getType(), true);
            if (name == "apply" && arguments.empty()) {
                if (!committing) fail("C++ memory apply requires the strobe phase", call);
                auto identity = memoryId(receiver);
                if (!appliedMemories.insert(identity).second) fail("repeated C++ memory apply unsupported", call);
                if (activeProcess >= 0) memoryCommits[identity] = activeProcess;
                return {};
            }
            fail("unsupported C++ memory method: " + name, call);
        }
        if (qualified == "debug_tick" && function->isExternC() && !function->hasBody()) {
            const unsigned sizes[] = {8, 8, 32, 32, 32, 8, 8, 32, 32};
            const bool outputs[] = {true, false, true, true, true, false, true, false, false};
            bool signature = function->getNumParams() == 9 && !function->isVariadic() &&
                context.hasSameType(function->getReturnType(), context.IntTy) && width(context.IntTy) == 32;
            for (unsigned index = 0; signature && index < 9; ++index) {
                auto type = sizes[index] == 8 ? context.UnsignedCharTy : context.IntTy;
                signature = context.hasSameType(function->getParamDecl(index)->getType(),
                    outputs[index] ? context.getPointerType(type) : type);
            }
            if (!signature) fail("unsupported debug_tick C ABI", call);
            if (!working || structural || committing) fail("debug_tick requires a C++ work transaction", call);
            Value inputs;
            for (unsigned index = 0; index < 9; ++index) {
                if (outputs[index]) {
                    if (arguments[index].key.empty() || width(arguments[index].type) != sizes[index] ||
                        arguments[index].selectedWidth || arguments[index].bitSelection)
                        fail("debug_tick requires addressable scalar outputs", call);
                    auto offset = number(graph.resolved(arguments[index].offset));
                    if (!offset) fail("dynamic debug_tick output address unsupported", call);
                    for (unsigned previous = 0; previous < index; ++previous)
                        if (outputs[previous] && arguments[previous].key == arguments[index].key) {
                            auto previousOffset = *number(graph.resolved(arguments[previous].offset));
                            if (*offset < previousOffset + sizes[previous] && previousOffset < *offset + sizes[index])
                                fail("aliased debug_tick output addresses unsupported", call);
                        }
                }
                auto bits = resize(read(arguments[index]), sizes[index]);
                inputs.insert(inputs.end(), bits.begin(), bits.end());
            }
            // One effect owns the callback; word-sized projections expose its
            // outputs without splitting the call or widening every graph node.
            auto result = hostEffect("host_debug_tick", 32, inputs);
            for (unsigned index = 0; index < 9; ++index) if (outputs[index]) {
                auto bits = graph.add("host_debug_output", sizes[index], {result.front()}, {}, constant(index, 4));
                write(arguments[index], value(bits, sizes[index] == 8 ? context.UnsignedCharTy : context.IntTy));
            }
            return value(result, call->getType());
        }
        if (qualified == "jtag_tick" && function->isExternC() && !function->hasBody()) {
            bool signature = function->getNumParams() == 5 && !function->isVariadic() &&
                context.hasSameType(function->getReturnType(), context.IntTy) && width(context.IntTy) == 32;
            for (unsigned index = 0; signature && index < 5; ++index)
                signature = context.hasSameType(function->getParamDecl(index)->getType(),
                    index < 4 ? context.getPointerType(context.UnsignedCharTy) : context.UnsignedCharTy);
            if (!signature) fail("unsupported jtag_tick C ABI", call);
            if (!working || structural || committing) fail("jtag_tick requires a C++ work transaction", call);
            Value inputs;
            for (unsigned index = 0; index < 5; ++index) {
                if (index < 4) {
                    if (arguments[index].key.empty() || width(arguments[index].type) != 8 ||
                        arguments[index].selectedWidth || arguments[index].bitSelection)
                        fail("jtag_tick requires addressable byte outputs", call);
                    auto offset = number(graph.resolved(arguments[index].offset));
                    if (!offset) fail("dynamic jtag_tick output address unsupported", call);
                    for (unsigned previous = 0; previous < index; ++previous)
                        if (arguments[previous].key == arguments[index].key) {
                            auto previousOffset = *number(graph.resolved(arguments[previous].offset));
                            if (*offset < previousOffset + 8 && previousOffset < *offset + 8)
                                fail("aliased jtag_tick output addresses unsupported", call);
                        }
                }
                auto bits = resize(read(arguments[index]), 8);
                inputs.insert(inputs.end(), bits.begin(), bits.end());
            }
            auto result = hostEffect("host_jtag_tick", 64, inputs);
            for (unsigned index = 0; index < 4; ++index)
                write(arguments[index], value(slice(result, 32 + 8 * index, 8), context.UnsignedCharTy));
            return value(slice(result, 0, 32), call->getType());
        }
        if (qualified == "random" && function->isExternC() && !function->hasBody() &&
            function->param_empty() && !function->isVariadic() &&
            context.hasSameType(function->getReturnType(), context.LongTy)) {
            if (!working || structural || committing)
                fail("random() requires a C++ work transaction", call);
            // Host state is not a combinational producer. Keep each call's
            // execution predicate and ordering even when its value is dead.
            return value(hostEffect("host_random", width(call->getType())), call->getType());
        }
        if (name == "bits" && !receiver.type.isNull() && arguments.size() == 2 &&
            (templateName(payload(receiver.type)) == "cpphdl::logic" || templateName(payload(receiver.type)) == "cpphdl::cat" || packedArray(payload(receiver.type)) ||
             templateName(receiver.type) == "cpphdl::memory_row" ||
             integerWrapperWidth(payload(receiver.type)))) {
            // Packed arrays share logic's bit layout, independent of byte or
            // element storage. Lower the public slice without entering .data.
            auto count = receiver.selectedWidth ? receiver.selectedWidth : width(receiver.type);
            auto highBits = resize(read(arguments[0]), 64), lowBits = resize(read(arguments[1]), 64);
            auto highValue = number(graph.resolved(highBits)), lowValue = number(graph.resolved(lowBits));
            if (!highValue || !lowValue) {
                if (count > 64 && receiver.rangeMask.empty()) {
                    if (receiver.key.empty() || templateName(call->getType()) != "cpphdl::logic_bits")
                        return value(wideSliceRead(read(receiver), highBits, lowBits), call->getType());
                    // Keep addressable proxies tied to the original storage.
                    // write() reads its latest value, preserving other slices
                    // and the ordering of consecutive/overlapping updates.
                    initial(receiver);
                    if (!receiver.extent) receiver.extent = width(receiver.type);
                    receiver.selectedWidth = count;
                    receiver.rangeMask = wideSliceMask(count, highBits, lowBits);
                    receiver.rangeLow = lowBits;
                    receiver.type = call->getType();
                    return receiver;
                }
                // A runtime slice is a masked word update, not an array of
                // aligned elements. Keep both endpoints so unaligned slices
                // preserve all neighboring bits without quadratic mux trees.
                if (count > 64 || !receiver.rangeMask.empty()) fail("wide or nested dynamic C++ bit range unsupported", call);
                auto mask = graph.binary("and",
                    graph.binary("shl", Value(count, 1), lowBits, count),
                    graph.binary("shr", Value(count, 1), graph.binary("sub", constant(count - 1, 64), highBits, 64), count), count);
                auto valid = graph.binary("and", graph.binary("lt", highBits, constant(count, 64), 1),
                    graph.unary("not", graph.binary("lt", highBits, lowBits, 1)), 1);
                mask = graph.mux(valid, mask, Value(count, 0));
                if (receiver.key.empty())
                    return value(graph.binary("shr", graph.binary("and", read(receiver), mask, count), lowBits, count), call->getType());
                initial(receiver);
                if (!receiver.extent) receiver.extent = width(receiver.type);
                receiver.selectedWidth = count;
                receiver.rangeMask = mask; receiver.rangeLow = lowBits;
                receiver.type = call->getType();
                return receiver;
            }
            auto high = *highValue, low = *lowValue;
            if (low > high || high >= count) fail("invalid C++ bit range", call);
            if (receiver.key.empty()) return value(slice(read(receiver), low, high - low + 1), call->getType());
            initial(receiver);
            if (!receiver.extent) receiver.extent = width(receiver.type);
            addOffset(receiver, constant(low, 64));
            receiver.selectedWidth = high - low + 1;
            receiver.type = call->getType();
            return receiver;
        }
        if (!receiver.type.isNull() && (templateName(payload(receiver.type)) == "cpphdl::logic" ||
                                      templateName(payload(receiver.type)) == "cpphdl::cat")) {
            // get() returns a value, so select the bit directly for both
            // addressable storage and temporary concatenations.
            if (name == "get" && arguments.size() == 1)
                return cast(value(graph.binary("shr", read(receiver), read(arguments[0]), 1), context.BoolTy), call->getType());
            if (name == "set" && arguments.size() == 2) {
                auto position = number(graph.resolved(read(arguments[0])));
                auto count = width(receiver.type);
                if (!position) fail("dynamic logic::set index unsupported", call);
                if (*position >= count) {
                    auto bit = number(graph.resolved(slice(read(arguments[1]), 0, 1)));
                    // firtool clears unused bits in the last storage byte.
                    // Those zero padding bits are absent from the value graph.
                    if (*position >= (count + 7) / 8 * 8 || !bit || *bit)
                        fail("nonzero or out-of-storage logic padding write", call);
                    return {};
                }
                write(index(receiver, arguments[0], context.BoolTy),
                      value(slice(read(arguments[1]), 0, 1), context.BoolTy));
                return {};
            }
        }
        if (qualified == "cpphdl::byteswap") {
            // Like concatenation, byte reversal only rewires logical bits.
            // Do not interpret logic's private byte storage as packed fields.
            auto count = width(call->getType());
            auto source = read(cast(arguments.at(0), call->getType()));
            Value result(count, 0);
            auto bytes = (count + 7) / 8;
            for (unsigned bit = 0; bit < count; ++bit) {
                auto destination = (bytes - 1 - bit / 8) * 8 + bit % 8;
                if (destination < count) result[destination] = source[bit];
            }
            return value(result, call->getType());
        }
        if (qualified == "cpphdl::repeat") {
            auto part = read(arguments.at(0));
            auto count = valueWidth(call->getType());
            if (part.empty() || count % part.size()) fail("invalid C++ replication", call);
            Value result;
            while (result.size() < count) result.insert(result.end(), part.begin(), part.end());
            return value(result, call->getType());
        }
        if (qualified == "cpphdl::reduce_and" || qualified == "cpphdl::reduce_or" || qualified == "cpphdl::reduce_xor")
            return value(graph.unary(name == "reduce_and" ? "all" : name == "reduce_or" ? "any" : "parity", read(arguments.at(0))), call->getType());
        if (qualified == "cpphdl::sv_bits") {
            auto high = integer(arguments.at(1)), low = integer(arguments.at(2));
            auto count = high >= low ? std::min<uint64_t>(high - low + 1, width(call->getType())) : 0;
            return value(resize(slice(read(arguments.at(0)), low, count), width(call->getType())), call->getType());
        }
        // A bound value can be sliced without constructing a logic_bits proxy.
        // Keep this read-only, constant-index path independent of storage-range
        // handling: temporary values have no writeback destination.
        if (name == "bits" && !receiver.type.isNull() && receiver.key.empty() &&
            templateName(payload(receiver.type)) == "cpphdl::logic" && arguments.size() == 2) {
            auto high = number(graph.resolved(read(arguments[0])));
            auto low = number(graph.resolved(read(arguments[1])));
            if (high && low) {
                if (*low > *high || *high >= width(receiver.type)) fail("invalid C++ bit range", call);
                return value(slice(read(receiver), *low, *high - *low + 1), call->getType());
            }
        }
        if (qualified == "cpphdl::sv_insert_field") {
            auto parameters = function->getTemplateSpecializationArgs();
            auto offset = (*parameters)[0].getAsIntegral().getLimitedValue();
            auto target = arguments.at(0);
            if (!target.extent) target.extent = width(target.type);
            addOffset(target, constant(offset, 64));
            target.type = arguments.at(1).type;
            write(target, arguments.at(1)); return {};
        }
        if (resetting && !receiver.type.isNull() && templateName(receiver.type) == "cpphdl::reg" &&
            (name == "clr" || name == "set")) {
            if ((name == "clr" && !arguments.empty()) || (name == "set" && arguments.size() != 1))
                fail("unsupported asynchronous register reset", call);
            initial(receiver);
            claim(resetOwners, receiver.key);
            auto next = nextRegister(receiver);
            write(next, name == "clr" ? value(Value(width(next.type), 0), next.type) : arguments[0]);
            return {};
        }
        if (name == "strobe" && !receiver.type.isNull() && templateName(receiver.type) == "cpphdl::reg") {
            if (!committing || !arguments.empty()) fail("unsupported register commit", call);
            if (receiver.key.starts_with("$")) {
                auto current = receiver; current.type = payload(receiver.type);
                write(current, nextRegister(receiver));
                return {};
            }
            initial(receiver);
            if (activeProcess >= 0) {
                if (graph.resolved(executionGuard()) != Value{1}) fail("conditional multiclock register strobe: " + receiver.key);
                claim(commitOwners, receiver.key);
            }
            committed.insert(receiver.key);
            return {};
        }
        if (working && !receiver.type.isNull() && templateName(receiver.type) == "cpphdl::reg" &&
            name == "clr" && arguments.empty()) {
            initial(receiver);
            auto next = receiver;
            next.key += "._next";
            next.type = payload(receiver.type);
            write(next, value(Value(width(next.type), 0), next.type));
            // clr() also changes the value seen by subsequent statements in
            // this C++ work call; graph state itself still commits on the edge.
            auto current = receiver; current.type = payload(receiver.type);
            write(current, value(Value(width(current.type), 0), current.type), true);
            return {};
        }
        if (qualified == "cpphdl::Module::assignIf") {
            if (!structural || arguments.size() != 4 || !interface(arguments[2].type) || !interface(arguments[3].type))
                fail("assignIf requires two structural interface endpoints", call);
            using Endpoint = std::pair<Item, bool>;
            std::map<std::string, Endpoint> endpoints[2];
            std::function<void(Item, std::string, bool, unsigned)> collect;
            collect = [&](Item item, std::string prefix, bool flip, unsigned side) {
                auto record = clean(item.type)->getAsCXXRecordDecl();
                for (const auto& base : record->bases()) if (interface(base.getType())) {
                    auto inherited = item; inherited.type = base.getType();
                    collect(inherited, prefix, flip, side);
                }
                for (auto member : record->fields()) {
                    auto leaf = member->getNameAsString();
                    auto child = field(item, member);
                    if (interface(child.type)) collect(child, prefix + leaf + ".", flip != std::string_view(leaf).ends_with("_out"), side);
                    else if (port(child.type)) {
                        if (!std::string_view(leaf).ends_with("_in") && !std::string_view(leaf).ends_with("_out"))
                            fail("interface port requires a direction suffix", call);
                        endpoints[side][prefix + leaf] = {child, flip != std::string_view(leaf).ends_with("_out")};
                    }
                }
            };
            for (unsigned side = 0; side < 2; ++side) {
                const auto& owner = arguments[side];
                const auto& endpoint = arguments[side + 2];
                if (!module(owner.type) || !endpoint.key.starts_with(owner.key + "."))
                    fail("assignIf endpoint does not belong to its module", call);
                if (owner.key != receiver.key && (!owner.key.starts_with(receiver.key + ".") ||
                    owner.key.find('.', receiver.key.size() + 1) != std::string::npos))
                    fail("assignIf may connect only this module and its immediate children", call);
                auto memberName = endpoint.key.substr(endpoint.key.find_last_of('.') + 1);
                if (auto bracket = memberName.find('['); bracket != std::string::npos) memberName.resize(bracket);
                collect(endpoint, "", std::string_view(memberName).ends_with("_out"), side);
            }
            if (endpoints[0].size() != endpoints[1].size()) fail("assignIf interface shape mismatch", call);
            bool parent0 = arguments[0].key == receiver.key, parent1 = arguments[1].key == receiver.key;
            if (parent0 && parent1) fail("assignIf requires a child endpoint", call);
            for (const auto& [leaf, a] : endpoints[0]) {
                if (!endpoints[1].count(leaf)) fail("assignIf interface member mismatch", call);
                const auto& b = endpoints[1].at(leaf);
                if (!context.hasSameType(payload(a.first.type), payload(b.first.type))) fail("assignIf port type mismatch", call);
                bool drivesA = a.second != parent0, drivesB = b.second != parent1;
                if (drivesA == drivesB) fail("assignIf direction mismatch", call);
                const auto& target = drivesA ? b.first : a.first;
                const auto& source = drivesA ? a.first : b.first;
                if (auto previous = interfaceBindings.find(target.key); previous != interfaceBindings.end()) {
                    if (previous->second.key != source.key)
                        fail("interface port connected more than once: " + target.key, call);
                }
                interfaceBindings[target.key] = source;
            }
            for (unsigned side = 0; side < 2; ++side) if (arguments[side].key != receiver.key)
                if (auto assign = method(arguments[side].type, "_assign")) invoke(assign, arguments[side], {});
            return {};
        }
        if (qualified == "cpphdl::sv_assign_field") { write(arguments.at(0), arguments.at(1)); return {}; }
        if (qualified == "cpphdl::sv_assign_bit") { write(index(arguments.at(0), arguments.at(1), context.BoolTy), arguments.at(2)); return {}; }
        if (qualified == "cpphdl::pack_value" || qualified == "cpphdl::unpack_value" || qualified == "cpphdl::convert_packed" || qualified == "cpphdl::sv_cast" || qualified == "cpphdl::sv_unsigned" || name == "__hdlcpp_array_cast") return cast(arguments.at(0), call->getType());
        if (name == "pack" && !receiver.type.isNull() &&
            (templateName(payload(receiver.type)) == "cpphdl::logic" ||
             templateName(payload(receiver.type)) == "cpphdl::array" || integerWrapperWidth(payload(receiver.type))))
            return cast(receiver, call->getType());
        if (name == "to_ullong" && !receiver.type.isNull() && templateName(receiver.type) == "cpphdl::memory_row")
            return cast(receiver, call->getType());
        if (name == "slice" && !receiver.type.isNull()) {
            auto params = function->getTemplateSpecializationArgs();
            if (!params || params->size() < 2) fail("dynamic C++ slice unsupported", call);
            auto low = (*params)[1].getAsIntegral().getLimitedValue();
            return value(slice(read(receiver), low, width(call->getType())), call->getType());
        }
        if ((name == "r_or" || name == "r_and" || name == "r_xor") && !receiver.type.isNull())
            return value(graph.unary(name == "r_or" ? "any" : name == "r_and" ? "all" : "parity", read(receiver)), call->getType());
        if (qualified == "std::move" || qualified == "std::forward" || qualified == "std::as_const") return arguments.at(0);
        return invoke(function, receiver, arguments);
    }
    static uint64_t maximumUnsigned(const Value& value) {
        uint64_t maximum = 0;
        for (unsigned bit = 0; bit < std::min<size_t>(64, value.size()); ++bit)
            if (value[bit]) maximum |= uint64_t(1) << bit;
        return maximum;
    }
    bool firtoolHelper(const FunctionDecl* function, std::string_view parameters, std::string_view expected) {
        // Recognize the shipped helper's complete body, not just its name.
        // An edited helper must continue through ordinary C++ lowering.
        auto primary = function->getPrimaryTemplate();
        if (!primary || primary->getTemplateParameters()->size() != parameters.size() || function->getNumParams() != 2 || !function->hasBody()) return false;
        std::map<std::string, std::string> names;
        for (unsigned i = 0; i < parameters.size(); ++i)
            names[primary->getTemplateParameters()->getParam(i)->getNameAsString()] = std::string(1, parameters[i]);
        names[function->getParamDecl(0)->getNameAsString()] = "V";
        names[function->getParamDecl(1)->getNameAsString()] = "A";
        auto location = function->getBody()->getBeginLoc();
        if (location.isMacroID()) return false;
        auto text = Lexer::getSourceText(CharSourceRange::getTokenRange(function->getBody()->getSourceRange()),
                                         context.getSourceManager(), context.getLangOpts());
        if (text.empty()) return false;
        const auto buffer = text.str(); // Raw lexing requires a NUL-terminated buffer.
        Lexer lexer(location, context.getLangOpts(), buffer.data(), buffer.data(), buffer.data() + buffer.size());
        lexer.SetCommentRetentionState(true);
        std::string normalized;
        for (;;) {
            Token token; lexer.LexFromRawLexer(token);
            if (token.is(tok::eof)) break;
            auto offset = token.getLocation().getRawEncoding() - location.getRawEncoding();
            if (offset > buffer.size() || token.getLength() > buffer.size() - offset) return false;
            auto word = buffer.substr(offset, token.getLength());
            normalized += (names.count(word) ? names.at(word) : word) + " ";
        }
        return normalized == expected;
    }
    bool firtoolArrayLookup(const FunctionDecl* function) {
        return firtoolHelper(function, "WNI", "{ cpphdl :: logic < W > result = 0 ; size_t first = static_cast < uint64_t > ( A ) * W ; "
            "for ( size_t bit = 0 ; bit < W ; ++ bit ) if ( first + bit < W * N ) "
            "result . set ( bit , V . get ( first + bit ) ) ; return result ; } ");
    }
    Value hostEffect(const std::string& operation, unsigned count, Value inputs = {}) {
        auto enabled = executionGuard();
        auto result = graph.add(operation, count, previousEffect, inputs, enabled);
        previousEffect = {result.front()};
        ++effectCount;
        return result;
    }
    bool memoStatement(const Stmt* statement) {
        if (firtoolMemoStatements.count(statement)) return true;
        const Expr* expression = dyn_cast<Expr>(statement);
        if (auto branch = dyn_cast<IfStmt>(statement)) expression = branch->getCond();
        if (!expression) return false;
        auto operation = dyn_cast<BinaryOperator>(expression->IgnoreParenImpCasts());
        if (!operation) return false;
        auto member = dyn_cast<MemberExpr>(operation->getLHS()->IgnoreParenImpCasts());
        auto clock = dyn_cast<DeclRefExpr>(operation->getRHS()->IgnoreParenImpCasts());
        return member && clock && member->getMemberDecl()->getNameAsString().starts_with("__prev__system_clock_") && clock->getDecl()->getNameAsString() == "_system_clock";
    }
    bool dead(const Value& predicate) {
        return number(graph.resolved(predicate)) == std::optional<uint64_t>{0};
    }
    Value both(const Value& a, const Value& b) { return graph.binary("and", a, b, 1); }
    Value either(const Value& a, const Value& b) { return graph.binary("or", a, b, 1); }
    void collectExits(Flow& into, const Flow& from, const Value& enabled) {
        into.breaks = either(into.breaks, both(enabled, from.breaks));
        into.continues = either(into.continues, both(enabled, from.continues));
        auto returning = both(enabled, from.returns);
        if (from.result && !dead(returning)) {
            if (!into.result) into.result = from.result;
            else if (!from.result->type.isNull()) {
                if (from.result->closure || into.result->closure || containsHierarchy(from.result->type))
                    fail("dynamic C++ object return unsupported");
                auto merged = value(graph.mux(returning, read(*from.result), read(*into.result)),
                                    from.result->type);
                if (templateName(merged.type) == "cpphdl::reg")
                    merged.registerNext = graph.mux(returning, read(nextRegister(*from.result)),
                                                   read(nextRegister(*into.result)));
                into.result = std::move(merged);
            }
        }
        into.returns = either(into.returns, returning);
    }
    // Gate both SSA writes and transactional effects, never just the return
    // value. This also prevents dead suffixes from invoking unsupported calls.
    Flow guardedStatement(const Stmt* body, const Value& enabled, bool continuationLocals = false) {
        if (dead(enabled)) return {};
        if (number(graph.resolved(enabled)) == std::optional<uint64_t>{1}) return statement(body);
        if (structural || committing) fail("dynamic structural/commit C++ condition", body);
        auto before = cells;
        llvm::SaveAndRestore path(effectPath);
        effectPath.emplace_back(enabled, true);
        auto flow = statement(body);
        auto after = cells;
        cells = before;
        merge(enabled, before, after, before);
        if (continuationLocals) {
            // A function's own locals are unobservable on paths that already
            // returned. Keeping their old value invents an uninitialized SSA
            // dependency. Caller references, state and loop exits stay gated.
            for (const auto& key : after.changedKeys(before))
                if (key.starts_with("$local") && std::stoul(key.substr(6)) > functionSerialBegin)
                    if (auto bits = after.lookup(key)) cells.setShared(key, *bits);
        }
        return flow;
    }
    void appendStatement(Flow& flow, const Stmt* body) {
        auto enabled = flow.normal;
        if (dead(enabled)) return;
        auto next = guardedStatement(body, enabled,
            !dead(flow.returns) && dead(flow.breaks) && dead(flow.continues));
        collectExits(flow, next, enabled);
        flow.normal = both(enabled, next.normal);
    }
    bool instanceLabelField(const Expr* expression) {
        auto member = dyn_cast<MemberExpr>(expression->IgnoreParenImpCasts());
        return member && declarationName(member->getMemberDecl()) == "cpphdl::Module::__inst_name"
            && !member->getBase()->HasSideEffects(context);
    }
    bool instanceLabelValue(const Expr* expression) {
        expression = expression->IgnoreImplicit();
        if (isa<StringLiteral>(expression) || instanceLabelField(expression)) return true;
        if (auto construct = dyn_cast<CXXConstructExpr>(expression))
            return construct->getNumArgs() == 1 && instanceLabelValue(construct->getArg(0));
        if (auto operation = dyn_cast<CXXOperatorCallExpr>(expression)) {
            if (operation->getOperator() != OO_Plus || operation->getNumArgs() != 2) return false;
            return instanceLabelValue(operation->getArg(0)) && instanceLabelValue(operation->getArg(1));
        }
        return false;
    }
    std::optional<std::string> terminatingDiagnostic(const CompoundStmt* body) {
        if (body->size() != 2 || !working || structural || committing) return {};
        auto first = body->body_begin();
        auto expression = dyn_cast<Expr>(*first);
        auto print = expression ? dyn_cast<CallExpr>(expression->IgnoreImplicit()) : nullptr;
        expression = dyn_cast<Expr>(*(first + 1));
        auto stop = expression ? dyn_cast<CallExpr>(expression->IgnoreImplicit()) : nullptr;
        auto printer = print ? print->getDirectCallee() : nullptr;
        auto stopper = stop ? stop->getDirectCallee() : nullptr;
        if (!printer || !stopper || !printer->isExternC() || !stopper->isExternC() ||
            printer->getNameAsString() != "printf" || stopper->getNameAsString() != "exit" ||
            stop->getNumArgs() != 1 || evaluated(stop->getArg(0)) != std::optional<uint64_t>{1} ||
            (print->getNumArgs() != 1 && print->getNumArgs() != 2)) return {};
        auto format = dyn_cast<StringLiteral>(print->getArg(0)->IgnoreParenImpCasts());
        if (!format) return {};
        auto message = format->getString().str();
        if (print->getNumArgs() == 2) {
            auto label = dyn_cast<CXXMemberCallExpr>(print->getArg(1)->IgnoreParenImpCasts());
            if (!label || label->getNumArgs() || label->getMethodDecl()->getNameAsString() != "c_str" ||
                !instanceLabelField(label->getImplicitObjectArgument()) || !message.starts_with("%s") ||
                message.find('%', 2) != std::string::npos) return {};
            message.replace(0, 2, object.key);
        }
        else if (message.find('%') != std::string::npos) return {};
        return message;
    }
    Flow statement(const Stmt* body) {
        if (!body || isa<NullStmt>(body)) return {};
        if (auto attributed = dyn_cast<AttributedStmt>(body)) return statement(attributed->getSubStmt());
        if (isa<BreakStmt>(body)) {
            Flow flow; flow.normal = {0}; flow.breaks = {1}; return flow;
        }
        if (isa<ContinueStmt>(body)) {
            Flow flow; flow.normal = {0}; flow.continues = {1}; return flow;
        }
        // _LAZY_COMB's timestamp is a runtime cache, not retained hardware.
        // Only its exact clock-guard/update shape is removed here.
        if (memoStatement(body)) return {};
        // hdlcpp removes diagnostic I/O, leaving literal stores to trace-only
        // strings. Discard only standalone stores; every observable string
        // read or operation remains an error, never a fabricated value.
        if (auto expression = dyn_cast<Expr>(body))
            if (auto assignment = dyn_cast<CXXOperatorCallExpr>(expression->IgnoreImplicit());
                assignment && assignment->getOperator() == OO_Equal && assignment->getNumArgs() == 2 &&
                diagnosticString(assignment->getArg(0)->getType()) &&
                isa<StringLiteral>(assignment->getArg(1)->IgnoreParenImpCasts())) {
                expr(assignment->getArg(0));
                return {};
            }
        // Instance labels are framework diagnostics, never hardware storage.
        // Reject arbitrary RHS calls rather than discard their side effects.
        if (auto expression = dyn_cast<Expr>(body))
            if (auto assignment = dyn_cast<CXXOperatorCallExpr>(expression->IgnoreImplicit());
                assignment && assignment->getOperator() == OO_Equal && assignment->getNumArgs() == 2 &&
                instanceLabelField(assignment->getArg(0)) && instanceLabelValue(assignment->getArg(1)))
                return {};
        if (auto compound = dyn_cast<CompoundStmt>(body)) {
            if (auto message = terminatingDiagnostic(compound)) {
                graph.add("assert_failure", 1, executionGuard(), {}, {}, *message);
                ++effectCount;
                // exit(1) also makes later locals unobservable, just like a
                // return. The validation still throws before state commit.
                Flow flow; flow.normal = {0}; flow.returns = {1}; return flow;
            }
            auto localBegin = localNames.size();
            llvm::SaveAndRestore localScope(locals);
            Flow flow;
            for (auto child : compound->body()) appendStatement(flow, child);
            // Returns already freeze their values. Keep writes to outer storage,
            // but do not carry dead block locals into later branch snapshots.
            releaseLocals(localBegin);
            return flow;
        }
        if (auto returned = dyn_cast<ReturnStmt>(body)) {
            auto result = expr(returned->getRetValue());
            if (!structural && !containsHierarchy(result.type) && !result.closure && !result.type.isNull() &&
                !returned->getRetValue()->getType()->isPointerType()) {
                auto frozen = value(read(result), result.type);
                if (templateName(result.type) == "cpphdl::reg") frozen.registerNext = read(nextRegister(result));
                frozen.memory = result.memory; frozen.memoryAddress = result.memoryAddress;
                result = frozen;
            }
            Flow flow; flow.normal = {0}; flow.returns = {1}; flow.result = result;
            return flow;
        }
        if (auto declarations = dyn_cast<DeclStmt>(body)) {
            for (auto declaration : declarations->decls()) if (auto variable = dyn_cast<VarDecl>(declaration)) {
                Item item; item.key = "$local" + std::to_string(++serial); item.type = variable->getType();
                describeLocal(item.key, variable);
                // Storage belongs to its declaration scope, not to the first
                // nested branch that happens to read or assign it.
                if (!variable->getType()->isReferenceType()) trackLocal(item.key);
                if (variable->getType()->isReferenceType()) item = expr(variable->getInit());
                else if (variable->hasInit()) {
                    auto initializer = expr(variable->getInit());
                    if (initializer.closure) item = initializer;
                    else {
                        write(item, initializer);
                        item.memory = initializer.memory; item.memoryAddress = initializer.memoryAddress;
                    }
                }
                locals[variable] = item;
            }
            return {};
        }
        if (auto branch = dyn_cast<IfStmt>(body)) {
            statement(branch->getInit());
            statement(branch->getConditionVariableDeclStmt());
            auto condition = graph.unary("any", read(expr(branch->getCond())));
            if (auto known = number(graph.resolved(condition))) return statement(*known ? branch->getThen() : branch->getElse());
            if (structural || committing) fail("dynamic structural/commit C++ condition", body);
            auto before = cells;
            llvm::SaveAndRestore path(effectPath);
            effectPath.emplace_back(condition, true);
            auto yes = statement(branch->getThen()); auto yesCells = cells;
            cells = before;
            effectPath.back().second = false;
            auto no = statement(branch->getElse()); auto noCells = cells;
            merge(condition, before, yesCells, noCells);
            Flow flow;
            flow.normal = graph.mux(condition, yes.normal, no.normal);
            collectExits(flow, yes, condition);
            collectExits(flow, no, graph.unary("not", condition));
            return flow;
        }
        if (auto selection = dyn_cast<SwitchStmt>(body)) {
            statement(selection->getInit());
            statement(selection->getConditionVariableDeclStmt());
            // Evaluate the selector exactly once, even if a case changes its source.
            auto selected = expr(selection->getCond());
            auto selector = value(read(selected), selected.type);
            auto compound = dyn_cast<CompoundStmt>(selection->getBody());
            if (!compound) fail("unsupported C++ switch body", body);
            struct Part { const Stmt* body; Value match; bool label = false, fallback = false; };
            std::vector<Part> parts;
            Value matched{0};
            auto selectorBits = graph.resolved(selector.bits);
            uint64_t fixedMask = 0, fixedValue = 0;
            unsigned variableBits = 0;
            if (selectorBits.size() <= 64) {
                for (unsigned index = 0; index < selectorBits.size(); ++index) {
                    if (selectorBits[index] < 2) {
                        fixedMask |= uint64_t(1) << index;
                        fixedValue |= selectorBits[index] << index;
                    } else ++variableBits;
                }
            }
            const bool boundedDomain = selectorBits.size() <= 64 && variableBits <= 12;
            std::set<uint64_t> coveredValues;
            for (auto child : compound->body()) {
                while (auto label = dyn_cast<SwitchCase>(child)) {
                    Value condition{0}; bool fallback = isa<DefaultStmt>(label);
                    if (auto item = dyn_cast<CaseStmt>(label)) {
                        if (item->getRHS()) fail("C++ case ranges unsupported", item);
                        auto labelValue = expr(item->getLHS());
                        condition = read(binary("==", selector, labelValue, context.BoolTy));
                        if (boundedDomain) {
                            auto labelBits = graph.resolved(read(cast(labelValue, selected.type)));
                            if (auto labelNumber = number(labelBits);
                                labelNumber && (*labelNumber & fixedMask) == fixedValue)
                                coveredValues.insert(*labelNumber);
                        }
                        matched = either(matched, condition);
                    }
                    parts.push_back({nullptr, condition, true, fallback});
                    child = label->getSubStmt();
                }
                parts.push_back({child, {}});
            }
            // A masked or narrow selector can be exhaustive even after C++
            // integral promotion. Prove coverage of its bounded bit domain;
            // do not turn an empty default into an invented zero assignment.
            const bool exhaustive = boundedDomain && coveredValues.size() == (size_t(1) << variableBits);
            if (exhaustive) matched = {1};
            // Lower each possible entry from the same environment. Sequential
            // guarded writes retain an unreachable old-value dependency even
            // when every entry writes (including default). Use the default's
            // environment as the merge fallback instead. Proven exhaustive
            // labels can supply that fallback too; otherwise keep the real
            // no-match path and its undriven diagnostics.
            auto before = cells;
            auto fallbackCells = before;
            std::vector<std::pair<Value, Environment>> alternatives;
            Flow flow; flow.normal = {0};
            for (size_t entry = 0; entry < parts.size(); ++entry) {
                if (!parts[entry].label) continue;
                auto match = parts[entry].fallback ? graph.unary("not", matched) : parts[entry].match;
                if (dead(match)) continue;
                if ((structural || committing) && !number(graph.resolved(match)))
                    fail("dynamic structural/commit C++ condition", body);
                cells = before;
                llvm::SaveAndRestore path(effectPath);
                effectPath.emplace_back(match, true);
                Flow branch;
                for (size_t index = entry + 1; index < parts.size() && !dead(branch.normal); ++index)
                    if (!parts[index].label) appendStatement(branch, parts[index].body);
                // Break exits only this switch; continue still targets the
                // enclosing loop. Return values and effects retain entry guards.
                branch.breaks = {0};
                collectExits(flow, branch, match);
                if (parts[entry].fallback) {
                    fallbackCells = cells;
                } else {
                    alternatives.emplace_back(match, cells);
                }
            }
            if (exhaustive && !alternatives.empty()) {
                fallbackCells = alternatives.back().second;
                alternatives.pop_back();
            }
            cells = fallbackCells;
            for (const auto& [match, branchCells] : alternatives) {
                auto accumulated = cells;
                merge(match, before, branchCells, accumulated);
            }
            flow.normal = graph.unary("not", either(flow.returns, flow.continues));
            return flow;
        }
        if (auto loop = dyn_cast<ForStmt>(body)) {
            statement(loop->getInit());
            // Separate the compile-time unrolling cursor from the observable
            // storage. A runtime break must leave i at the breaking iteration,
            // not at the final statically unrolled bound.
            std::string inductionKey;
            Value inductionValue;
            if (loop->getInc()) {
                const auto* increment = loop->getInc()->IgnoreImplicit()->IgnoreParenImpCasts();
                const Expr* destination = nullptr;
                if (auto unary = dyn_cast<UnaryOperator>(increment))
                    if (unary->isIncrementDecrementOp()) destination = unary->getSubExpr();
                if (auto binary = dyn_cast<BinaryOperator>(increment)) {
                    if (binary->isAssignmentOp()) destination = binary->getLHS();
                    if (binary->getRHS()->HasSideEffects(context))
                        fail("effectful C++ static loop increment unsupported", loop->getInc());
                }
                if (auto operation = dyn_cast<CXXOperatorCallExpr>(increment)) {
                    const auto op = operation->getOperator();
                    if ((op == OO_Equal || op == OO_PlusPlus || op == OO_MinusMinus ||
                         op == OO_PlusEqual || op == OO_MinusEqual) &&
                        operation->getNumArgs() && integerWrapperWidth(operation->getArg(0)->getType()))
                        destination = operation->getArg(0);
                }
                auto reference = destination ? dyn_cast<DeclRefExpr>(destination->IgnoreParenImpCasts()) : nullptr;
                if (reference && locals.count(reference->getDecl()) &&
                    locals.at(reference->getDecl()).key.starts_with("$local")) {
                    inductionKey = locals.at(reference->getDecl()).key;
                } else if (destination && isa<MemberExpr>(destination->IgnoreParenImpCasts()) &&
                           (clean(destination->getType())->isIntegralOrEnumerationType() ||
                            integerWrapperWidth(destination->getType())) &&
                           !destination->HasSideEffects(context)) {
                    // HDL loop counters can be module fields whose final value
                    // is observable. The initializer already went through write(),
                    // including its state/configuration ownership checks. Reuse
                    // the same cursor/exit handling as a local for a whole scalar
                    // field; do not accept slices, memory rows or register proxies.
                    auto target = expr(destination);
                    if (moduleFields.count(target.key) && cells.count(target.key) &&
                        !target.selectedWidth && !target.bitSelection && !target.memory &&
                        target.rangeMask.empty() && number(graph.resolved(target.offset)) == 0)
                        inductionKey = target.key;
                }
                if (inductionKey.empty())
                    fail("C++ static loop requires a local or scalar-field induction increment", loop->getInc());
                inductionValue = cells.at(inductionKey);
            }
            Flow flow;
            Value finished{0};
            for (unsigned iteration = 0; ; ++iteration) {
                if (dead(flow.normal)) break;
                if (iteration >= 65536) fail("C++ static loop limit", body);
                if (loop->getCond() && !integer(expr(loop->getCond()))) break;
                auto enabled = flow.normal;
                auto next = guardedStatement(loop->getBody(), enabled);
                if (!inductionKey.empty())
                    inductionValue = graph.mux(enabled, cells.at(inductionKey), inductionValue);
                finished = either(finished, both(enabled, next.breaks));
                collectExits(flow, next, enabled);
                flow.normal = both(enabled, either(next.normal, next.continues));
                if (dead(flow.normal)) break;
                // The existing graph loop model statically unrolls induction.
                // Keep its constant increment separate from runtime exit masks.
                // Side-effecting/dynamic loop increments are not static loops.
                if (loop->getInc()) {
                    auto effects = effectCount;
                    auto beforeIncrement = cells;
                    expr(loop->getInc());
                    if (effectCount != effects) fail("effectful C++ static loop increment unsupported", loop->getInc());
                    // Wrapper assignment/increment may create conversion
                    // temporaries, but cannot mutate any other existing storage.
                    for (const auto& key : cells.changedKeys(beforeIncrement))
                        if (key != inductionKey && (beforeIncrement.count(key) || !key.starts_with("$")))
                            fail("effectful C++ static loop increment unsupported", loop->getInc());
                    inductionValue = graph.mux(flow.normal, cells.at(inductionKey), inductionValue);
                }
            }
            if (!inductionKey.empty()) cells.set(inductionKey, std::move(inductionValue));
            flow.normal = either(finished, flow.normal);
            flow.breaks = {0}; flow.continues = {0};
            return flow;
        }
        if (auto expression = dyn_cast<Expr>(body)) { expr(expression); return {}; }
        fail(std::string("unsupported C++ statement: ") + body->getStmtClassName(), body);
    }
    const CXXMethodDecl* method(QualType type, const std::string& name) {
        auto record = clean(type)->getAsCXXRecordDecl();
        for (auto candidate : record->methods()) if (candidate->getNameAsString() == name) return candidate;
        for (const auto& base : record->bases()) if (auto found = method(base.getType(), name)) return found;
        return nullptr;
    }
public:
    Lowering(ASTContext& context, Sema& sema, std::vector<Clock> clocks = {}) : context(context), sema(sema) {
        graph.clocks = std::move(clocks);
    }
    void runClocks(const Item& root, const Value& reset) {
        // Each process reads the same current-state nodes. Strobe records
        // ownership, never committing state during AST lowering.
        for (size_t process = 0; process < graph.clocks.size() * 2; ++process) {
            auto work = method(root.type, processMethod(process));
            auto strobe = method(root.type, processMethod(process, true));
            auto handler = method(root.type, resetMethod(process));
            if (process % 2 && !work && !strobe && !handler) continue;
            if (!work || !strobe) fail("missing clock lifecycle pair: " + processMethod(process) + "/" + processMethod(process, true));
            activeProcess = int(process);
            working = true;
            if (handler) {
                asyncProcesses.insert(activeProcess);
                effectPath.emplace_back(reset, false);
            }
            invoke(work, root, {value(reset, context.BoolTy)});
            if (handler) effectPath.pop_back();
            working = false;
            committing = true;
            invoke(strobe, root, {});
            committing = false;
        }
        // Reset handlers are a separate elaboration of the same registers,
        // not another clock owner or a mutation of their normal next-state cone.
        for (auto process : asyncProcesses) {
            activeProcess = process;
            auto saved = cells;
            for (const auto& [key, bits] : registers) cells.set(key + "._next", bits);
            resetting = working = true;
            invoke(method(root.type, resetMethod(process)), root, {});
            resetting = working = false;
            for (const auto& [key, owner] : resetOwners) if (owner == process) {
                if (!nextOwners.count(key) || nextOwners.at(key) != process)
                    fail("asynchronous reset clock ownership mismatch: " + key);
                auto bits = graph.resolved(cells.at(key + "._next"));
                if (std::any_of(bits.begin(), bits.end(), [](Bit bit) { return bit > 1; }))
                    fail("asynchronous reset requires an unconditional constant value: " + key);
                resetValues[key] = std::move(bits);
            }
            cells = std::move(saved);
        }
        activeProcess = -1;
        for (const auto& [key, readers] : nextReaders)
            for (auto process : readers)
                if (!nextOwners.count(key) || nextOwners.at(key) != process) fail("cross-clock next-state read: " + key);
        for (const auto& [key, bits] : registers) {
            if (!nextOwners.count(key) || !commitOwners.count(key)) fail("missing clock work/strobe assignment for " + key);
            if (nextOwners.at(key) != commitOwners.at(key)) fail("clock work/strobe mismatch for " + key);
            auto process = nextOwners.at(key);
            if (asyncProcesses.count(process) && !resetValues.count(key)) fail("missing asynchronous reset assignment: " + key);
            graph.states.push_back({bits, cells.at(key + "._next"), {1}, process / 2, bool(process % 2),
                resetValues.count(key) ? reset : Value{}, resetValues.count(key) ? resetValues.at(key) : Value{}});
        }
        for (const auto& [memory, process] : memoryOwners)
            if (!memoryCommits.count(memory) || memoryCommits.at(memory) != process)
                fail("memory write/apply clock mismatch: " + graph.memories[memory].name);
        for (const auto& [memory, process] : pendingReaders)
            if (memoryOwners.count(memory) && memoryOwners.at(memory) != process)
                fail("cross-clock pending memory read");
        for (const auto& node : graph.nodes) if (node.hostEffect()) fail("multiclock host effects are not implemented");
        graph.clockContract = ClockContract::NamedEdges;
        graph.validateClocks();
    }
    void statistics() const {
        size_t directReads = 0, producerEdges = 0;
        size_t operandBytes = 0;
        for (const auto& node : graph.nodes)
            for (const auto* value : {&node.left, &node.right, &node.select})
                operandBytes += value->capacity() * sizeof(Bit);
        for (const auto& [key, reads] : getterReads) {
            directReads += reads->fields.size();
            producerEdges += reads->producers.size();
        }
        llvm::errs() << "C++ graph: nodes=" << graph.nodes.size() << " cells=" << cells.size()
                     << " methods=" << results.size() << " registers=" << registers.size()
                     << " getter_reads=" << directReads << " getter_edges=" << producerEdges
                     << " ast_bytes=" << context.getASTAllocatedMemory()
                     << " node_bytes=" << graph.nodes.size() * sizeof(Node)
                     << " operand_bytes=" << operandBytes
                     << " aliases=" << graph.aliases.size() << '\n';
        llvm::errs() << "C++ graph: peak_locals=" << peakLocals << '\n';
    }
    void run(const VarDecl* root, const std::string& output) {
        object.key = root->getNameAsString(); object.type = root->getType();
        // An extern template root need not have been instantiated by parsing.
        // Complete its type before inspecting bases, without constructing it.
        if (sema.RequireCompleteType(root->getLocation(), object.type, diag::err_incomplete_type))
            fail("incomplete C++ graph root type");
        if (!module(object.type)) fail("C++ graph root must derive from cpphdl::Module");
        if (synthesisExport) {
            std::set<const CXXRecordDecl*> visited;
            scheduledExport = containsClocked(object.type, visited);
        }
        auto rootObject = object;
        auto record = clean(root->getType())->getAsCXXRecordDecl();
        std::vector<std::pair<std::string, Item>> outputs;
        std::function<void(Item, const CXXRecordDecl*, std::string, bool)> collectPorts;
        collectPorts = [&](Item parent, const CXXRecordDecl* owner, std::string prefix, bool flip) {
          for (const auto& base : owner->bases()) if (interface(base.getType())) {
            Item inherited = parent; inherited.type = base.getType();
            collectPorts(inherited, clean(base.getType())->getAsCXXRecordDecl(), prefix, flip);
          }
          for (auto member : owner->fields()) {
            if (interface(member->getType())) {
                auto name = member->getNameAsString();
                collectPorts(field(parent, member), clean(member->getType())->getAsCXXRecordDecl(),
                             prefix + name + "__", flip != std::string_view(name).ends_with("_out"));
                continue;
            }
            if (!port(member->getType())) continue;
            auto item = field(parent, member);
            auto leaf = member->getNameAsString();
            if (flip) {
                if (std::string_view(leaf).ends_with("_out")) leaf.replace(leaf.size() - 4, 4, "_in");
                else if (std::string_view(leaf).ends_with("_in")) leaf.replace(leaf.size() - 3, 3, "_out");
            }
            auto name = prefix + leaf;
            auto projection = name.find("__field_");
            auto directionEnd = name.size();
            if (projection != std::string::npos) {
                auto projectedBase = std::string_view(name).substr(0, projection);
                if (projectedBase.ends_with("_in") || projectedBase.ends_with("_out")) directionEnd = projection;
            }
            auto baseName = std::string_view(name).substr(0, directionEnd);
            bool outputPort = baseName.ends_with("_out");
            bool inputPort = baseName.ends_with("_in");
            if (!outputPort && !inputPort) fail("top C++ ports require _in/_out direction suffix");
            if (!scheduledExport) name.erase(directionEnd - (outputPort ? 4 : 3), outputPort ? 4 : 3);
            if (inputPort) {
                auto bits = graph.wire(width(item.type), name, "input");
                originals[item.key] = bits; cells.set(item.key, bits);
                graph.ports.push_back({name, bits, true});
            } else outputs.emplace_back(name, item);
          }
        };
        collectPorts(object, record, "", false);
        progress("bind hierarchy");
        structural = true;
        if (auto assign = method(rootObject.type, "_assign")) invoke(assign, rootObject, {});
        structural = false;
        progress("read outputs");
        for (auto& [name, item] : outputs) graph.ports.push_back({name, read(item), false});
        auto reset = graph.wire(1, scheduledExport ? "reset" : "work_reset", "input");
        graph.ports.push_back({scheduledExport ? "reset" : "work_reset", reset, true});
        auto emitCompletedGraph = [&] {
            if (finalNativeGraph) {
                // Only a fully bound executable root can discard unused state.
                // Keep clocks, callbacks and memory effects observable, and
                // leave partition/synthesis graphs available for later consumers.
                graph.validateClocks();
                const auto removed = graph.pruneUnusedState();
                const auto unreachable = NativeStateReachability(graph).run();
                if (reportProgress && unreachable)
                    llvm::errs() << "C++ graph native reachability: proved_unreachable_fallbacks=" << unreachable << '\n';
                if (reportProgress)
                    llvm::errs() << "C++ graph final native pruning: removed_state_groups=" << removed
                                 << " retained_state_groups=" << graph.states.size() << '\n';
            }
            graph.writeCpp(output);
        };
        if (!graph.clocks.empty()) {
            for (const auto* name : {"_work", "_strobe"}) if (auto legacy = method(rootObject.type, name)) {
                instantiate(legacy);
                auto body = dyn_cast<CompoundStmt>(legacy->getBody());
                if (!body || !body->body_empty()) fail("named clocks cannot ignore root " + std::string(name));
            }
            runClocks(rootObject, reset);
            emitCompletedGraph();
            return;
        }
        progress("work");
        working = true;
        if (auto work = method(rootObject.type, "_work")) invoke(work, rootObject, {value(reset, context.BoolTy)});
        working = false;
        committing = true;
        if (auto strobe = method(rootObject.type, "_strobe")) invoke(strobe, rootObject, {});
        committing = false;
        // The ordinary C++ lifecycle is explicit: eval(true) executes one
        // _work/_strobe transaction; step() additionally settles its outputs.
        // Do not invent SV clocks or asynchronous events removed by conversion.
        for (const auto& [key, bits] : registers) {
            if (!committed.count(key)) continue;
            auto next = cells.lookup(key + "._next");
            // Constant-disabled inputs can eliminate every write to a
            // register. Its value-initialized next/current storage stays
            // equal throughout the lifecycle, so committing it is a hold.
            graph.states.push_back({bits, next ? **next : bits, {1}});
        }
        for (const auto& [key, bits] : blockingStates)
            graph.states.push_back({bits, cells.count(key) ? cells.at(key) : bits, {1}});
        for (const auto& write : graph.memoryWrites)
            if (!appliedMemories.count(write.memory)) fail("C++ memory writes without strobe apply: " + graph.memories[write.memory].name);
        graph.clockContract = ClockContract::RisingEdgeStep;
        for (const auto& [instance, pins] : scheduledPorts)
            if (!scheduledWork.count(instance) || !scheduledStrobe.count(instance)) fail("missing scheduled Clocked work/strobe: " + instance);
        emitCompletedGraph();
    }
};

class Consumer : public ASTConsumer {
    CompilerInstance& compiler;
    std::string root, output;
    bool& success;
    std::vector<Clock> clocks;
public:
    Consumer(CompilerInstance& compiler, std::string root, std::string output, bool& success, std::vector<Clock> clocks)
        : compiler(compiler), root(std::move(root)), output(std::move(output)), success(success), clocks(std::move(clocks)) {}
    void HandleTranslationUnit(ASTContext& context) override {
        if (compiler.getDiagnostics().hasErrorOccurred()) return;
        // Parsing has popped the TU scope. Late template instantiation can
        // synthesize builtins (such as memcpy for implicit copy assignment),
        // whose declarations still need a live semantic insertion scope.
        Scope translationScope(nullptr, Scope::DeclScope, compiler.getDiagnostics());
        translationScope.setEntity(context.getTranslationUnitDecl());
        llvm::SaveAndRestore<Scope*> scope(compiler.getSema().TUScope, &translationScope);
        try {
            const VarDecl* found = nullptr;
            for (auto declaration : context.getTranslationUnitDecl()->decls())
                if (auto variable = dyn_cast<VarDecl>(declaration); variable && variable->getNameAsString() == root) found = variable;
            if (!found && (scheduledExport || synthesisExport)) for (auto declaration : context.getTranslationUnitDecl()->decls())
                if (auto record = dyn_cast<CXXRecordDecl>(declaration); record && record->getNameAsString() == root && record->isCompleteDefinition())
                    found = VarDecl::Create(context, context.getTranslationUnitDecl(), record->getLocation(), record->getLocation(),
                        &context.Idents.get("cpphdl_synth_top"), context.getRecordType(record), nullptr, SC_Extern);
            if (!found) throw std::runtime_error("C++ root variable not found: " + root);
            Lowering lowering(context, compiler.getSema(), clocks);
            try { lowering.run(found, output); }
            catch (...) { lowering.statistics(); throw; }
            lowering.statistics();
            success = !compiler.getDiagnostics().hasErrorOccurred();
        } catch (const std::exception& error) { llvm::errs() << "C++ graph: " << error.what() << '\n'; }
    }
};
class Action : public ASTFrontendAction {
    std::string root, output;
    bool& success;
    std::vector<Clock> clocks;
public:
    Action(std::string root, std::string output, bool& success, std::vector<Clock> clocks)
        : root(std::move(root)), output(std::move(output)), success(success), clocks(std::move(clocks)) {}
    TranslationUnitKind getTranslationUnitKind() override {
        // Native lowering requests reachable hardware bodies through Sema itself.
        // A complete TU also instantiates pending std::function implementations
        // for every port binding before we can lower anything. Defer that work
        // as Clang does for PCH: preserve the declarations and template patterns,
        // then instantiate the bodies actually consumed by the graph frontend.
        return finalNativeGraph ? TU_Prefix : TU_Complete;
    }
    bool BeginSourceFileAction(CompilerInstance& compiler) override {
        compiler.getDiagnostics().setSeverity(diag::err_cannot_open_file, diag::Severity::Ignored, SourceLocation());
        return true;
    }
    std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance& compiler, llvm::StringRef) override {
        return std::make_unique<Consumer>(compiler, root, output, success, clocks);
    }
};
class Factory : public tooling::FrontendActionFactory {
    std::string root, output;
    bool& success;
    std::vector<Clock> clocks;
public:
    Factory(std::string root, std::string output, bool& success, std::vector<Clock> clocks)
        : root(std::move(root)), output(std::move(output)), success(success), clocks(std::move(clocks)) {}
    std::unique_ptr<FrontendAction> create() override { return std::make_unique<Action>(root, output, success, clocks); }
};
inline int run(int argc, const char** argv, std::vector<std::string> includes) {
    scheduledExport = argc > 1 && std::string_view(argv[1]) == "--lower-scheduled-graph";
    synthesisExport = argc > 1 && std::string_view(argv[1]) == "--lower-synthesis-graph";
    finalNativeGraph = false;
    if (argc < 6) {
        llvm::errs() << "usage: cpphdl --lower-cpp-graph source.cc graph.cc root_variable [--final-native] [--clock NAME HZ ...] -- compiler flags\n";
        return 2;
    }
    if (!std::filesystem::is_regular_file(argv[2]) || std::filesystem::exists(argv[3])) {
        llvm::errs() << "C++ graph requires an existing source and a new output file\n";
        return 2;
    }
    int index = 5;
    std::vector<Clock> clocks;
    try {
        while (index < argc && std::string_view(argv[index]) != "--") {
            if (std::string_view(argv[index]) == "--final-native") {
                if (scheduledExport || synthesisExport)
                    throw std::runtime_error("--final-native requires an ordinary C++ native root");
                finalNativeGraph = true;
                ++index;
                continue;
            }
            if (std::string_view(argv[index]) != "--clock" || index + 2 >= argc)
                throw std::runtime_error("expected --clock NAME HZ or --");
            std::string frequency = argv[index + 2];
            if (frequency.empty() || frequency.find_first_not_of("0123456789") != std::string::npos)
                throw std::runtime_error("clock frequency must be a positive integer");
            clocks.push_back({argv[index + 1], std::stoull(frequency)});
            index += 3;
        }
        if (index == argc) throw std::runtime_error("missing -- before compiler flags");
        if (!clocks.empty()) {
            Graph check; check.clockContract = ClockContract::NamedEdges; check.clocks = clocks; check.validateClocks();
        }
    } catch (const std::exception& error) { llvm::errs() << error.what() << '\n'; return 2; }
    for (++index; index < argc; ++index) includes.emplace_back(argv[index]);
    tooling::FixedCompilationDatabase database(".", includes);
    tooling::ClangTool tool(database, {argv[2]});
    bool success = false;
    Factory factory(argv[4], argv[3], success, clocks);
    int status = tool.run(&factory);
    if (!success || status) { std::filesystem::remove(argv[3]); return 1; }
    return 0;
}
}
