#pragma once

#include <filesystem>
#include <bit>
#include <iostream>
#include "../include/cpphdl_graph.h"
#include "slang/driver/Driver.h"
#include "slang/ast/Compilation.h"
#include "slang/ast/ASTVisitor.h"
#include "slang/ast/EvalContext.h"
#include "slang/ast/expressions/AssignmentExpressions.h"
#include "slang/ast/expressions/CallExpression.h"
#include "slang/ast/expressions/ConversionExpression.h"
#include "slang/ast/expressions/MiscExpressions.h"
#include "slang/ast/expressions/OperatorExpressions.h"
#include "slang/ast/expressions/SelectExpressions.h"
#include "slang/ast/statements/ConditionalStatements.h"
#include "slang/ast/statements/LoopStatements.h"
#include "slang/ast/statements/MiscStatements.h"
#include "slang/ast/symbols/BlockSymbols.h"
#include "slang/ast/symbols/CompilationUnitSymbols.h"
#include "slang/ast/symbols/InstanceSymbols.h"
#include "slang/ast/symbols/MemberSymbols.h"
#include "slang/ast/symbols/PortSymbols.h"
#include "slang/ast/symbols/SubroutineSymbols.h"
#include "slang/ast/types/AllTypes.h"

namespace hdlcpp_native {
using namespace slang;
using namespace slang::ast;
using namespace cpphdl::graph;

// Elaborated types and symbol identities replace textual helper inference.
// Processes become SSA values; only nonblocking state survives into execution.
class Lowering {
    Graph graph;
    const InstanceSymbol& top;
    const Scope* scope;
    std::map<const ValueSymbol*, Value> signals;
    using Environment = std::map<const ValueSymbol*, Value>;
    Environment current, pending;
    std::set<const ValueSymbol*> locals, written;
    std::vector<const Symbol*> hardware;
    Value returned;
    Value lvalueReference;
    Value active{1};
    bool inFunction = false;
    bool inTask = false;
    unsigned controlDepth = 0;
    unsigned callDepth = 0;
    std::map<const ValueSymbol*, size_t> ram;
    struct BankedRam {
        struct Read { Value address, result; };
        struct Write { Value address, data, enabled; unsigned offset; };
        std::vector<Read> reads;
        std::vector<Write> writes;
    };
    std::map<size_t, BankedRam> bankedRam;
    bool sequentialProcess = false;
    Value processEnable{1};
    Value memoryActive{1};
    std::set<std::string> externalModules;
    struct ExternalPort { unsigned instance;std::string module,path,port,pin;bool input;unsigned bits; };
    std::vector<ExternalPort> externalPorts;
    unsigned externalCount=0;
    std::map<const ValueSymbol*,std::set<const SubroutineSymbol*>> references;
    std::set<size_t> undefinedFunctionStorage;
    std::set<const VariableSymbol*> taskInductionVariables;
    std::vector<const ValueSymbol*> nonblockingRegisters;
    std::vector<const VariableSymbol*> initializers;
    std::set<const ValueSymbol*> continuousTargets;

    const ValueSymbol* memoryBase(const Expression& expression) const {
        if (expression.kind != ExpressionKind::NamedValue && expression.kind != ExpressionKind::HierarchicalValue)
            return nullptr;
        auto& symbol = expression.as<ValueExpressionBase>().symbol;
        return ram.count(&symbol) ? &symbol : nullptr;
    }
    Value memoryAddress(const ValueSymbol& symbol, Value index, bool signedIndex=false) {
        const auto range = symbol.getType().getFixedRange();
        // Allow an extra sign bit before subtracting the lower bound. A wide
        // invalid selector must not wrap around to a valid 64-bit row number.
        const auto addressWidth = std::max<size_t>(64, index.size() + 1);
        index = resize(std::move(index), addressWidth, signedIndex);
        auto lower = resize(constant(uint64_t(range.lower()), 64), addressWidth, true);
        auto offset = graph.binary("sub", std::move(index), std::move(lower), addressWidth);
        if (addressWidth == 64) return offset;
        auto overflow = boolean(slice(offset, 64, addressWidth - 64));
        return graph.mux(overflow, constant(UINT64_MAX, 64), slice(offset, 0, 64));
    }
    Value memoryReadRow(size_t identity, const Value& address) {
        // The native read returns zero for the two-state form of an invalid
        // SV subscript. Checked C++HDL graph accesses are a separate contract.
        Value result;
        for(unsigned offset=0;offset<graph.memories[identity].width;offset+=64) {
            auto part=graph.add("memory_read",std::min(64u,graph.memories[identity].width-offset),address,
                                constant(identity,64),constant(offset/64,64));
            result.insert(result.end(),part.begin(),part.end());
        }
        return result;
    }
    Value memoryRead(const ValueSymbol& symbol, Value index, bool signedIndex=false) {
        const auto identity = ram.at(&symbol);
        auto address = memoryAddress(symbol, std::move(index), signedIndex);
        if (const auto banked = bankedRam.find(identity); banked != bankedRam.end()) {
            auto result = graph.wire(graph.memories[identity].width, symbol.getHierarchicalPath() + " read");
            banked->second.reads.push_back({std::move(address), result});
            return result;
        }
        return memoryReadRow(identity, address);
    }

    void lowerBankedRam() {
        for (auto& [identity, model] : bankedRam) {
            const auto memory = graph.memories[identity];
            std::set<unsigned> boundaries{0, memory.width};
            for (const auto& write : model.writes) {
                boundaries.insert(write.offset);
                boundaries.insert(write.offset + unsigned(write.data.size()));
            }
            std::vector<Value> results(model.reads.size());
            for (auto start = boundaries.begin(), end = std::next(start); end != boundaries.end(); ++start, ++end) {
                const auto count = *end - *start;
                const auto bank = start == boundaries.begin() ? identity : graph.memories.size();
                auto name = memory.name;
                if (boundaries.size() > 2) name += "[" + std::to_string(*end - 1) + ":" + std::to_string(*start) + "]";
                if (bank == identity) graph.memories[bank] = {name, count, memory.depth};
                else graph.memories.push_back({name, count, memory.depth});
                // All writes either cover this bank or leave it untouched.
                // Simultaneous writes to disjoint bit slices must both survive.
                for (const auto& write : model.writes) {
                    if (write.offset <= *start && write.offset + write.data.size() >= *end)
                        graph.memoryWrites.push_back({bank, write.address,
                            slice(write.data, *start - write.offset, count), write.enabled});
                }
                for (size_t index = 0; index < model.reads.size(); ++index) {
                    auto bits = memoryReadRow(bank, model.reads[index].address);
                    results[index].insert(results[index].end(), bits.begin(), bits.end());
                }
            }
            for (size_t index = 0; index < model.reads.size(); ++index)
                graph.connect(model.reads[index].result, results[index]);
        }
    }

    void discoverStorage() {
        struct RowWriters {
            const Symbol* first;
            bool multiple = false, eligible = true, wholeRows = true;
        };
        std::map<const ValueSymbol*, RowWriters> rowWriters;
        std::vector<const ValueSymbol*> arrays;
        std::set<const ValueSymbol*> registers;
        for (auto block : hardware) if (block->kind == SymbolKind::ProceduralBlock) {
            const auto& procedural = block->as<ProceduralBlockSymbol>();
            if (procedural.procedureKind == ProceduralBlockKind::Initial ||
                procedural.procedureKind == ProceduralBlockKind::Final) continue;
            auto visitor=makeVisitor([&](auto& self, const AssignmentExpression& assignment) {
                const auto& left = assignment.left();
                const auto* base = &left;
                const ElementSelectExpression* row = nullptr;
                for (;;) {
                    if (base->kind == ExpressionKind::ElementSelect) {
                        row = &base->as<ElementSelectExpression>();
                        base = &row->value();
                    }
                    else if (base->kind == ExpressionKind::RangeSelect) base = &base->as<RangeSelectExpression>().value();
                    else if (base->kind == ExpressionKind::MemberAccess) base = &base->as<MemberAccessExpression>().value();
                    else if (base->kind == ExpressionKind::Conversion) base = &base->as<ConversionExpression>().operand();
                    else break;
                }
                if (base->kind == ExpressionKind::NamedValue || base->kind == ExpressionKind::HierarchicalValue) {
                    const auto& symbol = base->as<ValueExpressionBase>().symbol;
                    if (assignment.isNonBlocking() && base == &left && registers.insert(&symbol).second)
                        nonblockingRegisters.push_back(&symbol);
                    const auto& type = symbol.getType().getCanonicalType();
                    if (type.kind == SymbolKind::FixedSizeUnpackedArrayType) {
                        const auto& array = type.as<FixedSizeUnpackedArrayType>();
                        if (array.elementType.isIntegral()) {
                            const auto [entry, inserted] = rowWriters.try_emplace(&symbol, RowWriters{block});
                            if (inserted) arrays.push_back(&symbol);
                            auto& writer = entry->second;
                            writer.multiple |= writer.first != block;
                            writer.eligible &= assignment.isNonBlocking() && row && &row->value() == base;
                            writer.wholeRows &= row == &left;
                        }
                    }
                }
                self.visitDefault(assignment);
            });
            procedural.getBody().visit(visitor);
        }
        for (const auto* symbol : arrays) {
            const auto& writers = rowWriters.at(symbol);
            if (!writers.eligible || (!writers.multiple && !writers.wholeRows)) continue;
            const auto& array = symbol->getType().getCanonicalType().as<FixedSizeUnpackedArrayType>();
            const auto identity = graph.memories.size();
            ram[symbol] = identity;
            graph.memories.push_back({symbol->getHierarchicalPath(), width(array.elementType), uint64_t(array.range.width())});
            if (!writers.wholeRows) bankedRam.try_emplace(identity);
        }
    }

    [[noreturn]] void fail(const std::string& message, SourceRange range = {}) const {
        auto& manager = *scope->getCompilation().getSourceManager();
        auto location = range.start();
        throw std::runtime_error(message + (location ? " at " + std::string(manager.getFileName(location)) + ":" + std::to_string(manager.getLineNumber(location)) : ""));
    }
    static unsigned width(const Type& type) {
        if (type.isFloating())
            return type.getCanonicalType().as<FloatingType>().floatKind == FloatingType::ShortReal ? 32 : 64;
        auto count = type.getBitstreamWidth();
        if (!count || count > 1048576) throw std::runtime_error("non-fixed hardware type");
        return unsigned(count);
    }
    Value bits(const ConstantValue& value) {
        if (value.isReal()) return constant(std::bit_cast<uint64_t>(double(value.real())),64);
        if (value.isShortReal()) return constant(std::bit_cast<uint32_t>(float(value.shortReal())),32);
        Value result;
        if (value.isInteger()) {
            const auto& integer = value.integer();
            for (unsigned offset = 0; offset < integer.getBitWidth(); ++offset) {
                auto bit = integer[int32_t(offset)];
                result.push_back(bit.isUnknown() ? 0 : bit.value);
            }
        } else if (value.isUnpacked()) {
            auto elements = value.elements();
            for (size_t index = elements.size(); index > 0; --index) {
                auto part = bits(elements[index - 1]);
                result.insert(result.end(), part.begin(), part.end());
            }
        } else fail("unsupported constant value");
        return result;
    }
    Value signal(const ValueSymbol& symbol) {
        if (symbol.kind == SymbolKind::ModportPort) return signal(modportTarget(symbol));
        auto found = signals.find(&symbol);
        if (found != signals.end()) return found->second;
        auto result = graph.wire(width(symbol.getType()), symbol.getHierarchicalPath());
        signals[&symbol] = result;
        return result;
    }
    Value read(const ValueSymbol& symbol) {
        if (symbol.kind == SymbolKind::ModportPort) return read(modportTarget(symbol));
        if(ram.count(&symbol)) {
            const auto range=symbol.getType().getFixedRange();
            if(uint64_t(range.width())*graph.memories[ram.at(&symbol)].width>1048576)
                fail("whole RAM value is too large; index its rows");
            Value result;
            for(int64_t offset=0;offset<range.width();++offset) {
                auto index=range.left>=range.right?range.lower()+offset:range.upper()-offset;
                auto row=memoryRead(symbol,constant(uint64_t(index),64));
                result.insert(result.end(),row.begin(),row.end());
            }
            return result;
        }
        auto found = current.find(&symbol);
        return found == current.end() ? signal(symbol) : found->second;
    }
    const ValueSymbol& modportTarget(const ValueSymbol& symbol) {
        const auto& port = symbol.as<ModportPortSymbol>();
        if (port.explicitConnection || !port.internalSymbol || !port.internalSymbol->isValue())
            fail("explicit modport expression unsupported");
        return port.internalSymbol->as<ValueSymbol>();
    }
    int64_t integer(const Expression& expression) {
        auto value = expr(expression);
        auto known = number(value);
        if (!known) fail("expected static integer", expression.sourceRange);
        return expression.type->isSigned() ? Graph::signedNumber(*known, value.size()) : int64_t(*known);
    }
    Value boolean(Value value) { return graph.unary("any", std::move(value)); }
    Value invert(Value value) { return graph.unary("not", std::move(value)); }
    Value both(Value left, Value right) { return graph.binary("and", boolean(left), boolean(right), 1); }
    Value either(Value left, Value right) { return graph.binary("or", boolean(left), boolean(right), 1); }

    Value wildcardMatch(const Value& value, const SVInt& pattern, bool ignoreX) {
        Value tested, expected;
        for (size_t lane = 0; lane < value.size(); ++lane) {
            const auto bit = pattern[int32_t(lane)];
            if (bit.isUnknown()) {
                if (ignoreX || bit.value == logic_t::z.value) continue;
                // A literal X cannot match a two-state bit in casez.
                return {0};
            }
            tested.push_back(value[lane]);
            expected.push_back(bit.value);
        }
        if (tested.empty()) return {1};
        return graph.binary("eq", std::move(tested), std::move(expected), 1);
    }

    Value inside(const InsideExpression& expression) {
        if (!expression.left().type->isIntegral()) fail("inside requires an integral operand", expression.sourceRange);
        auto value = expr(expression.left());
        Value match{0};
        for (auto item : expression.rangeList()) {
            if (!item->type->isIntegral() || item->kind == ExpressionKind::ValueRange)
                fail("inside requires integral set members", item->sourceRange);
            EvalContext context(ASTContext(*scope, LookupLocation::max));
            const auto pattern = item->eval(context);
            if (pattern && pattern.isInteger() && pattern.integer().hasUnknown()) {
                match = either(match, wildcardMatch(value, pattern.integer(), true));
            } else {
                auto member = pattern && pattern.isInteger() ? bits(pattern) : expr(*item);
                match = either(match, graph.binary("eq", value, member, 1));
            }
        }
        return match;
    }

    std::pair<int64_t, unsigned> selection(const Expression& expression) {
        if (expression.kind == ExpressionKind::MemberAccess) {
            const auto& member = expression.as<MemberAccessExpression>();
            if (member.member.kind != SymbolKind::Field || member.value().type->isUnpackedStruct())
                fail("unsupported member selection", expression.sourceRange);
            return {member.member.as<FieldSymbol>().bitOffset, width(*expression.type)};
        }
        if (expression.kind == ExpressionKind::ElementSelect) {
            const auto& element = expression.as<ElementSelectExpression>();
            auto range = element.value().type->getFixedRange();
            auto index = integer(element.selector());
            auto count = width(*expression.type);
            return {(range.left >= range.right ? index - range.right : range.right - index) * count, count};
        }
        const auto& rangeExpr = expression.as<RangeSelectExpression>();
        auto range = rangeExpr.value().type->getFixedRange();
        auto left = integer(rangeExpr.left()), right = integer(rangeExpr.right());
        auto element = rangeExpr.value().type->getArrayElementType();
        unsigned stride = element ? width(*element) : 1;
        int64_t lowest;
        if (rangeExpr.getSelectionKind() == RangeSelectionKind::Simple)
            lowest = range.left >= range.right ? std::min(left,right) - range.right : range.right - std::max(left,right);
        else {
            auto lowIndex = rangeExpr.getSelectionKind() == RangeSelectionKind::IndexedUp ? left : left - right + 1;
            lowest = range.left >= range.right ? lowIndex - range.right : range.right - (lowIndex + right - 1);
        }
        return {lowest * stride, width(*expression.type)};
    }

    Value readRange(const RangeSelectExpression& part) {
        auto source = expr(part.value());
        const auto kind = part.getSelectionKind();
        if (kind == RangeSelectionKind::Simple) {
            const auto [offset, count] = selection(part);
            return slice(source, offset, count);
        }
        auto selector = expr(part.left());
        const auto range = part.value().type->getFixedRange();
        const auto count = width(*part.type);
        const auto* element = part.value().type->getArrayElementType();
        const auto stride = element ? width(*element) : 1;
        const auto span = int64_t(count / stride) - 1;
        const auto backward = kind == RangeSelectionKind::IndexedDown ? span : 0;
        const auto forward = span - backward;
        const auto first = int64_t(range.lower()) - forward;
        const auto last = int64_t(range.upper()) + backward;
        const bool descending = range.left >= range.right;
        const bool signedIndex = part.left().type->isSigned();
        const auto origin = descending ? int64_t(range.right) + backward : int64_t(range.right) - forward;
        if (const auto known = number(selector)) {
            if (!signedIndex && *known > uint64_t(INT64_MAX)) return Value(count, 0);
            const auto index = signedIndex ? Graph::signedNumber(*known, selector.size()) : int64_t(*known);
            if (index < first || index > last) return Value(count, 0);
            return slice(source, (descending ? index - origin : origin - index) * stride, count);
        }
        if (selector.size() > 64) fail("indexed part-select base exceeds 64 bits", part.left().sourceRange);
        selector = resize(std::move(selector), 64, signedIndex);
        const std::string compare = signedIndex ? "slt" : "lt";
        const auto above = !signedIndex && first < 0 ? Value{1} :
            invert(graph.binary(compare, selector, constant(first, 64), 1));
        const auto below = !signedIndex && last < 0 ? Value{0} :
            invert(graph.binary(compare, constant(last, 64), selector, 1));
        const auto at = constant(origin, 64);
        auto offset = graph.binary("sub", descending ? selector : at, descending ? at : selector, 64);
        offset = graph.binary("mul", offset, constant(stride, 64), 64);
        // A partly out-of-range select keeps its in-range lanes. Pad both
        // sides with the graph's two-state representation of unknown bits.
        source.insert(source.begin(), count - 1, 0);
        source.resize(source.size() + count - 1, 0);
        offset = graph.binary("add", offset, constant(count - 1, 64), 64);
        auto selected = count <= 64 ? graph.add("word_slice", count, std::move(source), std::move(offset)) :
            graph.binary("shr", std::move(source), std::move(offset), count);
        return graph.mux(both(above, below), std::move(selected), Value(count, 0));
    }

    Value binary(BinaryOperator op, Value left, Value right, unsigned resultWidth, bool sign) {
        using B = BinaryOperator;
        if (op == B::LogicalAnd) return both(left,right);
        if (op == B::LogicalOr) return either(left,right);
        if (op == B::Equality || op == B::CaseEquality || op == B::Inequality || op == B::CaseInequality) {
            auto result = invert(graph.unary("any", graph.binary("xor", left, right, left.size())));
            return op == B::Inequality || op == B::CaseInequality ? invert(result) : result;
        }
        if (op == B::BinaryXnor) return invert(graph.binary("xor",left,right,resultWidth));
        if (op == B::GreaterThan || op == B::GreaterThanEqual) std::swap(left,right);
        if (op == B::LessThan || op == B::GreaterThan || op == B::LessThanEqual || op == B::GreaterThanEqual) {
            if (op == B::LessThanEqual || op == B::GreaterThanEqual)
                return invert(graph.binary(sign ? "slt" : "lt", right,left,1));
            return graph.binary(sign ? "slt" : "lt",left,right,1);
        }
        static const std::map<B,std::string> operations{
            {B::Add,"add"},{B::Subtract,"sub"},{B::Multiply,"mul"},{B::Divide,"div"},{B::Mod,"mod"},
            {B::BinaryAnd,"and"},{B::BinaryOr,"or"},{B::BinaryXor,"xor"},
            {B::LogicalShiftLeft,"shl"},{B::ArithmeticShiftLeft,"shl"},
            {B::LogicalShiftRight,"shr"},{B::ArithmeticShiftRight,"sar"}};
        if (!operations.count(op)) fail("unsupported binary operator " + std::string(toString(op)));
        auto operation = operations.at(op);
        if (operation == "sar" && !sign) operation = "shr";
        if (sign && (operation == "div" || operation == "mod")) fail("signed division not supported");
        return graph.binary(operation,left,right,resultWidth);
    }
    Value expr(const Expression& expression) {
        if (expression.kind != ExpressionKind::Assignment) {
            EvalContext context(ASTContext(*scope, LookupLocation::max));
            auto value = expression.eval(context);
            if (value && (value.isInteger() || value.isUnpacked() || value.isReal() || value.isShortReal())) return bits(value);
        }
        using E = ExpressionKind;
        switch (expression.kind) {
        case E::NamedValue: case E::HierarchicalValue:
            return read(expression.as<ValueExpressionBase>().symbol);
        case E::LValueReference:
            if (lvalueReference.empty()) fail("unbound compound-assignment reference");
            return lvalueReference;
        case E::Conversion: {
            const auto& conversion = expression.as<ConversionExpression>();
            const auto& from=*conversion.operand().type;
            if (conversion.conversionKind == ConversionKind::StreamingConcat) {
                auto operand = expr(conversion.operand());
                const auto count = width(*expression.type);
                if (operand.size() > count) fail("stream does not fit assignment target", expression.sourceRange);
                // Streams fill the destination from its most significant end.
                operand.insert(operand.begin(), count - operand.size(), 0);
                return operand;
            }
            if(expression.type->isFloating()) {
                auto operand=expr(conversion.operand());
                if(from.isFloating() && width(from)==width(*expression.type))return operand;
                if(width(from)>64)fail("real conversion requires an operand of at most 64 bits",expression.sourceRange);
                return graph.add(from.isFloating()?"fp_cast":from.isSigned()?"fp_from_signed":"fp_from_unsigned",
                                 width(*expression.type),operand);
            }
            if(from.isFloating())fail("numeric real-to-integer conversion unsupported; use $realtobits/$shortrealtobits for bit patterns",expression.sourceRange);
            return resize(expr(conversion.operand()),width(*expression.type),conversion.operand().type->isSigned());
        }
        case E::Inside: return inside(expression.as<InsideExpression>());
        case E::MemberAccess: {
            auto [offset,count] = selection(expression);
            return slice(expr(expression.as<MemberAccessExpression>().value()),offset,count);
        }
        case E::RangeSelect: return readRange(expression.as<RangeSelectExpression>());
        case E::ElementSelect: {
            const auto& element = expression.as<ElementSelectExpression>();
            auto index = expr(element.selector());
            if(auto symbol=memoryBase(element.value()))return memoryRead(*symbol,std::move(index),element.selector().type->isSigned());
            auto value = expr(element.value());
            if (number(index)) { auto [offset,count] = selection(expression); return slice(value,offset,count); }
            auto range = element.value().type->getFixedRange();
            auto count = width(*expression.type);
            Value result(count,0);
            for (int64_t item = range.lower(); item <= range.upper(); ++item) {
                auto offset = (range.left >= range.right ? item - range.right : range.right - item) * count;
                result = graph.mux(binary(BinaryOperator::Equality,index,constant(item,index.size()),1,false),slice(value,offset,count),result);
            }
            return result;
        }
        case E::Concatenation: {
            auto operands = expression.as<ConcatenationExpression>().operands();
            Value result;
            for (size_t index = operands.size(); index > 0; --index) {
                auto part = expr(*operands[index-1]); result.insert(result.end(),part.begin(),part.end());
            }
            return result;
        }
        case E::Streaming: {
            const auto& stream = expression.as<StreamingConcatenationExpression>();
            if (!stream.isFixedSize() || stream.getBitstreamWidth() > 1048576)
                fail("stream requires a fixed hardware size", expression.sourceRange);
            Value packed;
            packed.reserve(stream.getBitstreamWidth());
            const auto operands = stream.streams();
            for (size_t index = operands.size(); index > 0; --index) {
                const auto& item = operands[index - 1];
                if (item.withExpr) fail("stream with a range selector unsupported", expression.sourceRange);
                auto part = expr(*item.operand);
                packed.insert(packed.end(), part.begin(), part.end());
            }
            const auto block = stream.getSliceSize();
            if (block == 0 || block >= packed.size()) return packed;
            Value result;
            result.reserve(packed.size());
            // The leftmost partial slice becomes the least significant slice.
            for (size_t end = packed.size(); end != 0;) {
                const size_t start = end - (end % block ? end % block : block);
                result.insert(result.end(), packed.begin() + start, packed.begin() + end);
                end = start;
            }
            return result;
        }
        case E::Replication: {
            const auto& replication = expression.as<ReplicationExpression>();
            auto count = integer(replication.count());
            auto part = expr(replication.concat());
            if (count < 0 || uint64_t(count)*part.size() > 1048576) fail("replication too large");
            Value result;
            for (int64_t index = 0; index < count; ++index) result.insert(result.end(),part.begin(),part.end());
            return result;
        }
        case E::BinaryOp: {
            const auto& operation = expression.as<BinaryExpression>();
            if(operation.left().type->isFloating() || operation.right().type->isFloating()) {
                using B=BinaryOperator;
                static const std::map<B,std::string> ops{{B::Add,"fp_add"},{B::Subtract,"fp_sub"},{B::Multiply,"fp_mul"},{B::Divide,"fp_div"},
                    {B::Equality,"fp_eq"},{B::Inequality,"fp_ne"},{B::LessThan,"fp_lt"},{B::LessThanEqual,"fp_le"},
                    {B::GreaterThan,"fp_gt"},{B::GreaterThanEqual,"fp_ge"}};
                if(!ops.count(operation.op))fail("unsupported real binary operator",expression.sourceRange);
                auto left=expr(operation.left()),right=expr(operation.right());
                if(!operation.left().type->isFloating() || !operation.right().type->isFloating() || left.size()!=right.size())
                    fail("real operands require elaborated common precision",expression.sourceRange);
                return graph.add(ops.at(operation.op),width(*expression.type),left,right);
            }
            bool sign = operation.left().type->isSigned() &&
                        (OpInfo::isShift(operation.op) || operation.right().type->isSigned());
            return binary(operation.op,expr(operation.left()),expr(operation.right()),width(*expression.type),sign);
        }
        case E::UnaryOp: {
            const auto& operation = expression.as<UnaryExpression>();
            auto value = expr(operation.operand());
            using U = UnaryOperator;
            if(operation.operand().type->isFloating()) {
                if(operation.op==U::Plus)return value;
                if(operation.op==U::Minus) { // Negation flips the sign, including signed zero and NaNs.
                    auto sign=Value(value.size(),0);sign.back()=1;return graph.binary("xor",value,sign,value.size());
                }
                fail("unsupported real unary operator",expression.sourceRange);
            }
            switch(operation.op) {
            case U::Plus: return value;
            case U::Minus: return graph.binary("sub",Value(value.size(),0),value,value.size());
            case U::BitwiseNot: return invert(value);
            case U::LogicalNot: return invert(boolean(value));
            case U::BitwiseAnd: return graph.unary("all",value);
            case U::BitwiseOr: return boolean(value);
            case U::BitwiseXor: return graph.unary("parity",value);
            case U::BitwiseNand: return invert(graph.unary("all",value));
            case U::BitwiseNor: return invert(boolean(value));
            case U::BitwiseXnor: return invert(graph.unary("parity",value));
            default: {
                bool increment = operation.op == U::Preincrement || operation.op == U::Postincrement;
                auto updated = graph.binary(increment ? "add" : "sub",value,constant(1,value.size()),value.size());
                assign(operation.operand(),updated,false);
                return operation.op == U::Preincrement || operation.op == U::Predecrement ? updated : value;
            }
            }
        }
        case E::ConditionalOp: {
            const auto& condition = expression.as<ConditionalExpression>();
            Value test{1};
            for (auto& item : condition.conditions) {
                if (item.pattern) fail("conditional patterns unsupported");
                test = both(test,expr(*item.expr));
            }
            if (auto known = number(test)) return expr(*known ? condition.left() : condition.right());
            return graph.mux(test,expr(condition.left()),expr(condition.right()));
        }
        case E::Assignment: {
            const auto& assignment = expression.as<AssignmentExpression>();
            if (assignment.timingControl) fail("timed assignment unsupported",expression.sourceRange);
            auto savedReference = lvalueReference;
            if (assignment.op) lvalueReference = expr(assignment.left());
            auto value = expr(assignment.right());
            lvalueReference = std::move(savedReference);
            assign(assignment.left(),value,assignment.isNonBlocking());
            return value;
        }
        case E::SimpleAssignmentPattern: case E::StructuredAssignmentPattern: case E::ReplicatedAssignmentPattern: {
            auto elements = static_cast<const AssignmentPatternExpressionBase&>(expression).elements();
            Value result;
            for (size_t index = elements.size(); index > 0; --index) {
                auto part = expr(*elements[index-1]); result.insert(result.end(),part.begin(),part.end());
            }
            return result;
        }
        case E::Call: {
            const auto& call = expression.as<CallExpression>();
            if (call.isSystemCall()) {
                auto name=call.getSubroutineName();
                if(name=="$signed" || name=="$unsigned") {
                    if(call.arguments().size()!=1)fail("invalid signedness cast",expression.sourceRange);
                    // These casts preserve the operand bits. Slang carries the
                    // resulting signedness into comparisons, shifts and any
                    // enclosing width conversion; no numeric conversion occurs.
                    return resize(expr(*call.arguments()[0]),width(*expression.type),name=="$signed");
                }
                if(name=="$bitstoreal" || name=="$realtobits" || name=="$bitstoshortreal" || name=="$shortrealtobits") {
                    if(call.arguments().size()!=1)fail("invalid real bit conversion",expression.sourceRange);
                    return resize(expr(*call.arguments()[0]),width(*expression.type));
                }
                fail("nonconstant system call " + std::string(name),expression.sourceRange);
            }
            const auto& function = *std::get<0>(call.subroutine);
            if(!function.returnValVar) {
                if(call.hasOutputArgs())fail("task output/ref arguments are not supported",expression.sourceRange);
                if(++callDepth>64)fail("task expansion limit exceeded",expression.sourceRange);
                auto outerLocals=locals;
                auto outerInduction=std::move(taskInductionVariables);taskInductionVariables.clear();
                auto loops=makeVisitor([&](auto& self,const ForLoopStatement& loop){
                    for(auto variable:loop.loopVars)taskInductionVariables.insert(variable);
                    self.visitDefault(loop);
                });function.getBody().visit(loops);
                std::vector<Value> arguments;
                for(auto argument:call.arguments())arguments.push_back(expr(*argument));
                for(size_t i=0;i<arguments.size();++i) {
                    auto formal=function.getArguments()[i];locals.insert(formal);current[formal]=arguments[i];
                }
                bool outerTask=inTask;inTask=true;
                statement(function.getBody());
                inTask=outerTask;
                for(auto local:locals)if(!outerLocals.count(local)) {
                    current.erase(local);pending.erase(local);written.erase(local);
                }
                locals=std::move(outerLocals);taskInductionVariables=std::move(outerInduction);--callDepth;return {};
            }
            if (call.hasOutputArgs())
                fail("only value functions with input arguments are supported");
            if(function.defaultLifetime!=VariableLifetime::Automatic) {
                bool persistentInitializers=false;
                std::set<const VariableSymbol*> inductionVariables;
                auto loops=makeVisitor([&](auto& self,const ForLoopStatement& loop){
                    for(auto variable:loop.loopVars)inductionVariables.insert(variable);
                    self.visitDefault(loop);
                });
                function.getBody().visit(loops);
                auto visitor=makeVisitor([&](auto&,const VariableDeclStatement& d){
                    persistentInitializers|=d.symbol.getInitializer()!=nullptr &&
                        d.symbol.lifetime==VariableLifetime::Static && !inductionVariables.count(&d.symbol);
                });
                function.getBody().visit(visitor);
                if(persistentInitializers)fail("static function initializers require an automatic function: "+function.getHierarchicalPath(),expression.sourceRange);
            }
            if (++callDepth > 64) fail("function expansion limit exceeded");
            std::vector<Value> args;
            for (auto argument : call.arguments()) args.push_back(expr(*argument));
            auto savedCurrent = current, savedPending = pending;
            auto savedLocals = locals, savedWritten = written;
            auto savedActive = active, savedReturn = returned, savedMemoryActive = memoryActive;
            bool savedFunction = inFunction;
            auto savedControlDepth = controlDepth;
            auto outerUndefined=std::move(undefinedFunctionStorage);undefinedFunctionStorage.clear();
            controlDepth = 0;
            current.clear(); pending.clear(); locals.clear(); written.clear(); active={1};
            returned=Value(width(function.returnValVar->getType()),0); inFunction=true;
            memoryActive=both(savedMemoryActive,savedActive);
            for (size_t index = 0; index < args.size(); ++index) {
                current[function.getArguments()[index]] = args[index]; locals.insert(function.getArguments()[index]);
            }
            locals.insert(function.returnValVar);
            current[function.returnValVar] = graph.wire(width(function.returnValVar->getType()),function.getHierarchicalPath()+" return");
            for(auto bit:current[function.returnValVar])undefinedFunctionStorage.insert(Graph::owner(bit));
            statement(function.getBody());
            for (auto symbol : written) if (!locals.count(symbol)) {
                if(references[symbol]!=std::set<const SubroutineSymbol*>{&function})
                    fail("function writes observable module storage",expression.sourceRange);
                for(auto bit:signal(*symbol))if(bit>1)undefinedFunctionStorage.insert(Graph::owner(bit));
            }
            // Explicit returns capture their value when reached. Only paths still
            // active at function end use an implicit assignment to its name.
            auto result = graph.mux(active,current.at(function.returnValVar),returned);
            std::set<size_t> visited;
            std::function<void(Bit)> checkDefined=[&](Bit raw) {
                auto bit=graph.resolve(raw);if(bit<2)return;auto owner=Graph::owner(bit);
                if(!visited.insert(owner).second)return;
                if(undefinedFunctionStorage.count(owner))fail("function reads storage before defining its returned value",expression.sourceRange);
                const auto& n=graph.nodes[owner];for(auto* operands:{&n.left,&n.right,&n.select})for(auto input:*operands)checkDefined(input);
            };
            for(auto bit:result)checkDefined(bit);
            undefinedFunctionStorage=std::move(outerUndefined);
            current=std::move(savedCurrent); pending=std::move(savedPending); locals=std::move(savedLocals); written=std::move(savedWritten);
            active=savedActive; returned=savedReturn; memoryActive=savedMemoryActive; inFunction=savedFunction;
            controlDepth=savedControlDepth;
            --callDepth;
            return result;
        }
        default: fail("unsupported expression " + std::string(toString(expression.kind)),expression.sourceRange);
        }
    }
    const Expression& selectBase(const Expression& select) {
        using E = ExpressionKind;
        if (select.kind == E::ElementSelect) return select.as<ElementSelectExpression>().value();
        if (select.kind == E::RangeSelect) return select.as<RangeSelectExpression>().value();
        return select.as<MemberAccessExpression>().value();
    }
    void memoryWrite(const ValueSymbol& symbol, const ElementSelectExpression& row,
                     const Expression& target, Value value, bool nonblocking, const Value& guard) {
        if (!nonblocking || !sequentialProcess)
            fail("RAM writes require a clocked nonblocking assignment", target.sourceRange);
        const auto identity = ram.at(&symbol);
        auto address = memoryAddress(symbol, expr(row.selector()), row.selector().type->isSigned());
        // SystemVerilog discards writes through an invalid index.
        const auto inRange = graph.binary("lt", address, constant(graph.memories[identity].depth, 64), 1);
        auto enabled = both(inRange, both(processEnable, both(memoryActive, both(active, guard))));
        if (auto banked = bankedRam.find(identity); banked != bankedRam.end()) {
            value = resize(std::move(value), width(*target.type));
            int64_t offset = 0;
            for (auto select = &target; select != &row;) {
                offset += selection(*select).first;
                select = &selectBase(*select);
                const auto end = std::min(offset + int64_t(value.size()), int64_t(width(*select->type)));
                const auto start = std::max<int64_t>(0, offset);
                if (start >= end) return;
                value = slice(value, start - offset, unsigned(end - start));
                offset = start;
            }
            banked->second.writes.push_back({std::move(address), std::move(value), std::move(enabled), unsigned(offset)});
            return;
        }
        if (&target != &row) fail("partial RAM row writes require a fixed slice", target.sourceRange);
        graph.memoryWrites.push_back({identity, std::move(address),
            resize(std::move(value), graph.memories[identity].width), std::move(enabled)});
    }
    void assign(const Expression& target, Value value, bool nonblocking, Value guard = {1}) {
        using E = ExpressionKind;
        if (target.kind == E::Assignment) {
            const auto& connection = target.as<AssignmentExpression>();
            if (!connection.isLValueArg()) fail("unsupported nested assignment target", target.sourceRange);
            const auto& source = *connection.right().unwrapImplicitConversions().type;
            assign(connection.left(), resize(std::move(value), width(*connection.left().type), source.isSigned()),
                   nonblocking, std::move(guard));
            return;
        }
        for (auto part = &target; part->kind == E::ElementSelect || part->kind == E::RangeSelect ||
             part->kind == E::MemberAccess; part = &selectBase(*part)) {
            if (part->kind == E::ElementSelect) {
                const auto& element = part->as<ElementSelectExpression>();
                if (const auto* symbol = memoryBase(element.value())) {
                    memoryWrite(*symbol, element, target, std::move(value), nonblocking, guard);
                    return;
                }
            }
        }
        if (target.kind == E::NamedValue || target.kind == E::HierarchicalValue) {
            const auto& rawSymbol = target.as<ValueExpressionBase>().symbol;
            const auto& symbol = rawSymbol.kind == SymbolKind::ModportPort ? modportTarget(rawSymbol) : rawSymbol;
            if(nonblocking&&inTask&&locals.count(&symbol))fail("task-local nonblocking storage is not supported",target.sourceRange);
            auto& environment = nonblocking ? pending : current;
            auto old = environment.count(&symbol) ? environment.at(&symbol) : read(symbol);
            // Function environments are private SSA temporaries. Updating them on
            // a returned path is harmless: that path's result was captured.
            // Guarding them by the live mask would introduce false reads of
            // uninitialized temporaries after an earlier conditional return.
            environment[&symbol] = graph.mux(both(inFunction?Value{1}:active,guard),resize(value,old.size()),old);
            written.insert(&symbol);
            return;
        }
        if (target.kind == E::Conversion) { assign(target.as<ConversionExpression>().operand(),value,nonblocking,guard); return; }
        if (target.kind == E::Concatenation || target.kind == E::SimpleAssignmentPattern ||
            target.kind == E::StructuredAssignmentPattern || target.kind == E::ReplicatedAssignmentPattern) {
            auto operands = target.kind == E::Concatenation ? target.as<ConcatenationExpression>().operands() :
                static_cast<const AssignmentPatternExpressionBase&>(target).elements();
            unsigned offset = 0;
            for (size_t index = operands.size(); index > 0; --index) {
                const auto& operand = *operands[index - 1];
                const auto& type = operand.kind == E::Assignment ?
                    *operand.as<AssignmentExpression>().right().unwrapImplicitConversions().type : *operand.type;
                auto count = width(type);
                assign(operand,slice(value,offset,count),nonblocking,guard); offset += count;
            }
            return;
        }
        const Expression* base = nullptr;
        if (target.kind == E::MemberAccess) base = &target.as<MemberAccessExpression>().value();
        if (target.kind == E::RangeSelect) base = &target.as<RangeSelectExpression>().value();
        if (target.kind == E::ElementSelect) base = &target.as<ElementSelectExpression>().value();
        if (!base) fail("unsupported assignment target",target.sourceRange);
        // For NBA partial writes, preserve earlier scheduled updates but reads
        // of the RHS still use current (pre-edge) state.
        auto saved = current;
        if (nonblocking) for (auto& [symbol, update] : pending) current[symbol] = update;
        auto original = expr(*base);
        current = std::move(saved);
        auto replace = [&](int64_t offset, unsigned count, Value condition) {
            auto updated = original;
            for (unsigned index = 0; index < count; ++index)
                if (offset + index >= 0 && uint64_t(offset + index) < updated.size()) updated[offset+index] = index < value.size() ? value[index] : 0;
            assign(*base,updated,nonblocking,both(guard,condition));
        };
        if (target.kind == E::ElementSelect) {
            const auto& element = target.as<ElementSelectExpression>();
            auto selector = expr(element.selector());
            if (!number(selector)) {
                auto range = base->type->getFixedRange(); auto count = width(*target.type);
                for (int64_t item = range.lower(); item <= range.upper(); ++item) {
                    auto offset = (range.left >= range.right ? item-range.right : range.right-item)*count;
                    // Each guarded write must build on the previous one.
                    auto snapshot = current;
                    if (nonblocking) for (auto& [symbol, update] : pending) current[symbol] = update;
                    original = expr(*base); current = std::move(snapshot);
                    replace(offset,count,binary(BinaryOperator::Equality,selector,constant(item,selector.size()),1,false));
                }
                return;
            }
        }
        auto [offset,count] = selection(target); replace(offset,count,{1});
    }
    void declaration(const VariableSymbol& symbol) {
        locals.insert(&symbol);
        if(inTask&&!inFunction&&symbol.getInitializer()&&symbol.lifetime==VariableLifetime::Static&&!taskInductionVariables.count(&symbol))
            fail("static task initializer is not supported: "+symbol.getHierarchicalPath());
        if((inFunction||inTask)&&!symbol.getInitializer()) {
            auto value=graph.wire(width(symbol.getType()),symbol.getHierarchicalPath());
            if(inFunction)for(auto bit:value)undefinedFunctionStorage.insert(Graph::owner(bit));
            current[&symbol]=std::move(value);
        }else current[&symbol] = symbol.getInitializer() ? expr(*symbol.getInitializer()) : Value(width(symbol.getType()),0);
    }
    void branch(Value condition, const Statement& yes, const Statement* no) {
        if (auto known = number(condition)) { if (*known) statement(yes); else if (no) statement(*no); return; }
        // Merge complete branch results, not a sequence of guarded writes.
        // The latter retains a false read of the old output even with an else,
        // inventing a latch and defeating a static dependency schedule.
        auto before = current, beforePending = pending;
        auto outerActive=memoryActive, beforeLive=active, beforeReturn=returned;
        ++controlDepth;
        memoryActive=both(outerActive,condition);
        statement(yes);
        auto yesValues = current, yesPending = pending;
        auto yesLive=active,yesReturn=returned;
        current = before; pending = beforePending;active=beforeLive;returned=beforeReturn;
        memoryActive=both(outerActive,invert(condition));
        if (no) statement(*no);
        memoryActive=outerActive;
        --controlDepth;
        merge(condition,yesValues,yesPending);
        if(inFunction){active=graph.mux(condition,yesLive,active);returned=graph.mux(condition,yesReturn,returned);}
    }
    void merge(Value condition, const Environment& yes, const Environment& yesPending) {
        auto combine = [&](Environment& destination, const Environment& source, bool nba) {
            std::set<const ValueSymbol*> keys;
            for (auto& [symbol,value] : destination) keys.insert(symbol);
            for (auto& [symbol,value] : source) keys.insert(symbol);
            for (auto symbol : keys) {
                auto fallback = nba && current.count(symbol) ? current.at(symbol) : signal(*symbol);
                auto left = source.count(symbol) ? source.at(symbol) : fallback;
                auto right = destination.count(symbol) ? destination.at(symbol) : fallback;
                destination[symbol] = graph.mux(condition,left,right);
            }
        };
        combine(pending,yesPending,true);
        combine(current,yes,false);
    }
    // Parameter guards are elaboration checks, never simulated hardware state.
    // Reject any live assignment, runtime condition, timing control or other
    // side effect instead of silently dropping a general initial process.
    void initialCheck(const Statement& stmt) {
        using S=StatementKind;
        if (stmt.kind==S::Empty) return;
        if (stmt.kind==S::List) { for(auto child:stmt.as<StatementList>().list) initialCheck(*child); return; }
        if (stmt.kind==S::Block && stmt.as<BlockStatement>().blockKind==StatementBlockKind::Sequential) {
            initialCheck(stmt.as<BlockStatement>().body); return;
        }
        if (stmt.kind==S::Conditional) {
            const auto& condition=stmt.as<ConditionalStatement>(); bool selected=true;
            for (const auto& item:condition.conditions) {
                if(item.pattern) fail("initial parameter guard pattern unsupported",stmt.sourceRange);
                EvalContext context(ASTContext(*scope,LookupLocation::max));
                auto value=item.expr->eval(context);
                if(!value || !value.isInteger()) fail("initial guard must be a constant parameter expression",stmt.sourceRange);
                auto constantValue=number(bits(value));
                if(!constantValue) fail("initial parameter guard must be known",stmt.sourceRange);
                selected &= *constantValue!=0;
            }
            if(selected) initialCheck(condition.ifTrue);
            else if(condition.ifFalse) initialCheck(*condition.ifFalse);
            return;
        }
        if(stmt.kind==S::ExpressionStatement) {
            const auto& expression=stmt.as<ExpressionStatement>().expr;
            if(expression.kind==ExpressionKind::Call) {
                const auto& call=expression.as<CallExpression>();
                if(call.isSystemCall() && (call.getSubroutineName()=="$fatal" || call.getSubroutineName()=="$error"))
                    fail("initial parameter assertion failed: "+std::string(call.getSubroutineName()),stmt.sourceRange);
            }
        }
        fail("initial process only supports constant parameter assertions",stmt.sourceRange);
    }
    const Expression* countedLoopBound(const ForLoopStatement& loop) {
        if (loop.loopVars.size() != 1 || loop.steps.size() != 1 || !pureIntegralExpression(*loop.stopExpr)) return nullptr;
        const auto& step = loop.steps.front()->unwrapImplicitConversions();
        if (step.kind != ExpressionKind::UnaryOp) return nullptr;
        const auto& update = step.as<UnaryExpression>();
        using U = UnaryOperator;
        const bool increment = update.op == U::Preincrement || update.op == U::Postincrement;
        if (!increment && update.op != U::Predecrement && update.op != U::Postdecrement) return nullptr;
        const auto* index = loop.loopVars.front();
        auto isIndex = [&](const Expression& expr) {
            const auto& ref = expr.unwrapImplicitConversions();
            return ref.kind == ExpressionKind::NamedValue && &ref.as<NamedValueExpression>().symbol == index;
        };
        if (!isIndex(update.operand())) return nullptr;
        auto findBound = [&](auto& self, const Expression& expression) -> const Expression* {
            const auto& test = expression.unwrapImplicitConversions();
            if (test.kind != ExpressionKind::BinaryOp) return nullptr;
            const auto& comparison = test.as<BinaryExpression>();
            using B = BinaryOperator;
            if (comparison.op == B::LogicalAnd) {
                if (const auto* bound = self(self, comparison.left())) return bound;
                return self(self, comparison.right());
            }
            const bool less = comparison.op == B::LessThan || comparison.op == B::LessThanEqual;
            const bool greater = comparison.op == B::GreaterThan || comparison.op == B::GreaterThanEqual;
            const Expression* limit = nullptr;
            if ((increment ? less : greater) && isIndex(comparison.left())) limit = &comparison.right();
            if ((increment ? greater : less) && isIndex(comparison.right())) limit = &comparison.left();
            if (!limit) return nullptr;
            EvalContext context(ASTContext(*scope, LookupLocation::max));
            const auto constantLimit = limit->eval(context);
            return constantLimit && constantLimit.isInteger() && !constantLimit.integer().hasUnknown() ? &expression : nullptr;
        };
        return findBound(findBound, *loop.stopExpr);
    }

    void statement(const Statement& stmt) {
        // Unreachable statements (including subsequent loop iterations)
        // have no effects and need not be lowered.
        if(inFunction && number(active)==std::optional<uint64_t>(0))return;
        using S = StatementKind;
        switch(stmt.kind) {
        case S::Empty: return;
        case S::List: for (auto child : stmt.as<StatementList>().list) statement(*child); return;
        case S::Block:
            if (stmt.as<BlockStatement>().blockKind != StatementBlockKind::Sequential) fail("parallel block unsupported");
            statement(stmt.as<BlockStatement>().body); return;
        case S::VariableDeclaration: declaration(stmt.as<VariableDeclStatement>().symbol); return;
        case S::ExpressionStatement: expr(stmt.as<ExpressionStatement>().expr); return;
        case S::Conditional: {
            const auto& conditional = stmt.as<ConditionalStatement>(); Value test{1};
            for (auto& item : conditional.conditions) {
                if (item.pattern) fail("condition pattern unsupported");
                test = both(test,expr(*item.expr));
            }
            branch(test,conditional.ifTrue,conditional.ifFalse); return;
        }
        case S::Case: {
            const auto& cases = stmt.as<CaseStatement>();
            if (cases.condition == CaseStatementCondition::Inside) fail("case inside unsupported", stmt.sourceRange);
            auto value = expr(cases.expr);
            auto before = current, beforePending = pending;
            auto outerActive=memoryActive,beforeLive=active,beforeReturn=returned;
            ++controlDepth;
            std::vector<Value> conditions;
            uint64_t fixedMask = 0, fixedValue = 0;
            std::map<Bit, unsigned> selectorBits;
            std::vector<std::pair<unsigned, unsigned>> sameBit;
            // Slang can extend a narrow case expression to match an unsized
            // label. Count the reachable patterns after that extension.
            if (value.size() <= 64) for (unsigned lane = 0; lane < value.size(); ++lane) {
                const auto bit = graph.resolve(value[lane]);
                if (bit < 2) {
                    fixedMask |= uint64_t(1) << lane;
                    fixedValue |= bit << lane;
                } else {
                    const auto [first, inserted] = selectorBits.emplace(bit, lane);
                    if (!inserted) sameBit.emplace_back(first->second, lane);
                }
            }
            std::set<uint64_t> labels;
            for (auto& item : cases.items) {
                Value match{0};
                for (auto option : item.expressions) {
                    if (cases.condition != CaseStatementCondition::Normal) {
                        EvalContext context(ASTContext(*scope, LookupLocation::max));
                        auto pattern = option->eval(context);
                        if (!pattern || !pattern.isInteger())
                            fail("wildcard case requires constant integral labels", option->sourceRange);
                        if (pattern.integer().hasUnknown()) {
                            match = either(match, wildcardMatch(value, pattern.integer(),
                                cases.condition == CaseStatementCondition::WildcardXOrZ));
                            continue;
                        }
                    }
                    auto candidate = expr(*option);
                    if (value.size() <= 64) {
                        const auto label = number(graph.resolved(resize(candidate, value.size())));
                        if (label && (*label & fixedMask) == fixedValue &&
                            std::all_of(sameBit.begin(), sameBit.end(), [&](const auto& lanes) {
                                return (((*label >> lanes.first) ^ (*label >> lanes.second)) & 1) == 0;
                            })) labels.insert(*label);
                    }
                    match = either(match, binary(BinaryOperator::Equality, value, std::move(candidate), 1, false));
                }
                conditions.push_back(match);
            }
            size_t remaining = cases.items.size();
            const Statement* fallback = cases.defaultCase;
            if (remaining && value.size() <= 64 && selectorBits.size() < 64 &&
                labels.size() == (uint64_t(1) << selectorBits.size())) {
                // Every value selects an arm. Use the last arm as the
                // fallback so a missing default cannot invent a hold path.
                fallback = cases.items[--remaining].stmt;
            }
            Value matched{0};
            for(size_t index=0;index<remaining;++index)matched=either(matched,conditions[index]);
            memoryActive=both(outerActive,invert(matched));
            if (fallback) statement(*fallback);
            for (size_t index = remaining; index > 0; --index) {
                auto otherwise = current, otherwisePending = pending;
                auto otherwiseLive=active,otherwiseReturn=returned;
                current = before; pending = beforePending;active=beforeLive;returned=beforeReturn;
                Value earlier{0};
                for(size_t previous=0;previous+1<index;++previous)earlier=either(earlier,conditions[previous]);
                memoryActive=both(outerActive,both(conditions[index-1],invert(earlier)));
                statement(*cases.items[index-1].stmt);
                auto selected = current, selectedPending = pending;
                auto selectedLive=active,selectedReturn=returned;
                current = std::move(otherwise); pending = std::move(otherwisePending);
                active=otherwiseLive;returned=otherwiseReturn;
                merge(conditions[index-1],selected,selectedPending);
                if(inFunction) {
                    active=graph.mux(conditions[index-1],selectedLive,active);
                    returned=graph.mux(conditions[index-1],selectedReturn,returned);
                }
            }
            memoryActive=outerActive;
            --controlDepth;
            return;
        }
        case S::ForLoop: {
            const auto& loop = stmt.as<ForLoopStatement>();
            for (auto variable : loop.loopVars) declaration(*variable);
            for (auto initial : loop.initializers) expr(*initial);
            if (!loop.stopExpr) fail("unbounded for loop", stmt.sourceRange);
            const Expression* bound = nullptr;
            Value running{1};
            for (unsigned iteration = 0; iteration < 65536; ++iteration) {
                const auto condition = boolean(expr(*loop.stopExpr));
                const auto stop = number(condition);
                if (stop && !*stop) return;
                if (!stop && !bound) {
                    bound = countedLoopBound(loop);
                    if (!bound) fail("nonstatic for loop", stmt.sourceRange);
                }
                if (bound) {
                    const auto within = number(boolean(expr(*bound)));
                    if (!within) fail("nonstatic counted-loop bound", bound->sourceRange);
                    if (!*within) return;
                    // A data-dependent exit also disables every later
                    // iteration. Only the local induction variable advances.
                    running = both(running, condition);
                    branch(running, loop.body, nullptr);
                } else {
                    ++controlDepth;
                    statement(loop.body);
                    --controlDepth;
                }
                auto savedActive = active;
                active = {1};
                for (auto step : loop.steps) expr(*step);
                active = savedActive;
            }
            fail("for loop limit exceeded",stmt.sourceRange);
        }
        case S::Return: {
            if (!inFunction) fail("return outside value function unsupported",stmt.sourceRange);
            auto value = stmt.as<ReturnStatement>().expr;
            if (!value) fail("void return unsupported");
            returned=graph.mux(active,resize(expr(*value),returned.size()),returned);
            active={0};return;
        }
        default: fail("unsupported statement " + std::string(toString(stmt.kind)),stmt.sourceRange);
        }
    }
    Value trigger(const TimingControl& timing, bool resetEvent=false) {
        if (timing.kind == TimingControlKind::EventList) {
            Value result{0};
            bool first=true;
            for (auto event : timing.as<EventListControl>().events) {
                result = either(result,trigger(*event,!first));first=false;
            }
            return result;
        }
        if (timing.kind != TimingControlKind::SignalEvent) fail("unsupported sequential event");
        auto& event = timing.as<SignalEventControl>();
        if (event.iffCondition || (event.edge != EdgeKind::PosEdge && event.edge != EdgeKind::NegEdge))
            fail("unsupported sequential edge");
        auto value = boolean(expr(event.expr));
        const bool asynchronousReset=resetEvent && event.edge==EdgeKind::NegEdge;
        auto previous = graph.add("state",1,constant(event.edge == EdgeKind::NegEdge,1),{},{},
                                  asynchronousReset?"async reset history":"event history");
        graph.states.push_back({previous,value,{1}});
        if(asynchronousReset)graph.ports.push_back({"__cpphdl_async_reset_"+std::to_string(graph.states.size()),
                                                    Value{value[0],previous[0]},false});
        return event.edge == EdgeKind::PosEdge ? both(value,invert(previous)) : both(invert(value),previous);
    }
    void finish(bool sequential, Value enable = {1}) {
        for (auto symbol : written) {
            if (locals.count(symbol)) continue;
            auto target = signal(*symbol);
            if (sequential) {
                if(current.count(symbol)&&pending.count(symbol))
                    fail("mixed blocking/nonblocking module storage is not supported");
                // Blocking temporaries keep source-order SSA reads inside the
                // process. A queued NBA, when present, supplies the final
                // stored value. Dead module temporaries disappear normally.
                const auto& next = pending.count(symbol)?pending.at(symbol):current.at(symbol);
                for (size_t offset = 0; offset < target.size();) {
                    if (graph.resolve(next[offset]) == graph.resolve(target[offset])) { ++offset; continue; }
                    auto end = offset + 1;
                    while (end < target.size() && graph.resolve(next[end]) != graph.resolve(target[end])) ++end;
                    auto name=symbol->getHierarchicalPath();
                    if(!pending.count(symbol))name="SV blocking storage:"+name;
                    auto state = graph.wire(end-offset,name,"state");
                    graph.connect(slice(target,offset,end-offset),state);
                    graph.states.push_back({state,slice(next,offset,end-offset),enable});
                    offset = end;
                }
            } else {
                if (pending.count(symbol)) fail("nonblocking comb assignment unsupported");
                auto value = current.at(symbol);
                for (size_t index = 0; index < value.size(); ++index)
                    if (graph.resolve(value[index]) != graph.resolve(target[index])) graph.connect({target[index]},{value[index]});
            }
        }
    }
    void clear() { current.clear(); pending.clear(); locals.clear(); written.clear(); active={1}; }
    static bool pureIntegralExpression(const Expression& expression) {
        if (!expression.type->isIntegral()) return false;
        bool pure = true;
        auto visitor = makeVisitor(
            [&](auto& self, const UnaryExpression& value) {
                switch (value.op) {
                    case UnaryOperator::Preincrement: case UnaryOperator::Postincrement:
                    case UnaryOperator::Predecrement: case UnaryOperator::Postdecrement: pure = false; return;
                    default: self.visitDefault(value); break;
                }
            },
            [&](auto& self, const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, AssignmentExpression> || std::is_same_v<T, CallExpression> ||
                              std::is_same_v<T, NewArrayExpression> || std::is_same_v<T, NewClassExpression> ||
                              std::is_same_v<T, NewCovergroupExpression>) pure = false;
                else self.visitDefault(value);
            });
        expression.visit(visitor);
        return pure;
    }
    void collect(const Symbol& symbol) {
        if (symbol.kind == SymbolKind::Variable && symbol.as<VariableSymbol>().getInitializer())
            initializers.push_back(&symbol.as<VariableSymbol>());
        if (symbol.kind == SymbolKind::Instance) {
            const auto& instance = symbol.as<InstanceSymbol>();
            hardware.push_back(&symbol);
            if(externalModules.count(std::string(instance.getDefinition().name)))return;
            for (const auto& member : instance.body.members()) collect(member);
        } else if (symbol.kind == SymbolKind::GenerateBlock) {
            if (!symbol.as<GenerateBlockSymbol>().isUninstantiated)
                for (const auto& member : symbol.as<GenerateBlockSymbol>().members()) collect(member);
        } else if (symbol.kind == SymbolKind::GenerateBlockArray || symbol.kind == SymbolKind::InstanceArray) {
            for (const auto& member : symbol.as<Scope>().members()) collect(member);
        } else if (symbol.kind == SymbolKind::Net && symbol.as<NetSymbol>().getInitializer())
            hardware.push_back(&symbol);
        else if (symbol.kind == SymbolKind::ContinuousAssign || symbol.kind == SymbolKind::ProceduralBlock)
            hardware.push_back(&symbol);
    }
public:
    explicit Lowering(const InstanceSymbol& instance,std::set<std::string> external={}) :
        top(instance), scope(&instance.body),externalModules(std::move(external)) {}
    void run(const std::string& output) {
        for (auto portSymbol : top.body.getPortList()) {
            if (portSymbol->kind != SymbolKind::Port) fail("top interface ports unsupported");
            auto& port = portSymbol->as<PortSymbol>();
            if (port.hasInitializer()) fail("top port initializer unsupported");
            if (!port.internalSymbol || !port.internalSymbol->isValue()) fail("complex top port unsupported");
            if (port.direction != ArgumentDirection::In && port.direction != ArgumentDirection::Out) fail("inout port unsupported");
            auto& symbol = port.internalSymbol->as<ValueSymbol>();
            auto value = graph.wire(width(port.getType()),std::string(port.name),port.direction == ArgumentDirection::In ? "input" : "wire");
            signals[&symbol] = value;
            graph.ports.push_back({std::string(port.name),value,port.direction == ArgumentDirection::In});
        }
        collect(top);
        const SubroutineSymbol* referencingFunction = nullptr;
        auto collector = makeVisitor(
            [&](auto& self, const SubroutineSymbol& value) {
                auto saved = referencingFunction;
                referencingFunction = &value;
                self.visitDefault(value);
                referencingFunction = saved;
            },
            [&](auto&, const NamedValueExpression& value) {
                references[&value.symbol].insert(referencingFunction);
            },
            [&](auto&, const HierarchicalValueExpression& value) {
                references[&value.symbol].insert(referencingFunction);
            });
        top.visit(collector);
        discoverStorage();
        for (auto symbol : hardware) {
            clear(); scope = symbol->getParentScope();
            sequentialProcess=false;processEnable={1};memoryActive={1};
            if (symbol->kind == SymbolKind::Instance) {
                auto& instance = symbol->as<InstanceSymbol>();
                if (&instance == &top) continue;
                const auto module=std::string(instance.getDefinition().name);
                const bool external=externalModules.count(module);
                unsigned externalId=externalCount;
                if(external)++externalCount;
                for (auto connection : instance.getPortConnections()) {
                    if (connection->port.kind == SymbolKind::InterfacePort) continue;
                    if (connection->port.kind != SymbolKind::Port) fail("complex instance port unsupported");
                    auto& port = connection->port.as<PortSymbol>();
                    if (port.direction == ArgumentDirection::Out && port.hasInitializer())
                        fail("output port initializer unsupported");
                    auto expression = connection->getExpression();
                    if (!expression) continue;
                    if (!port.internalSymbol || !port.internalSymbol->isValue()) fail("complex internal port unsupported");
                    auto& internal = port.internalSymbol->as<ValueSymbol>();
                    if(external) {
                        auto name="__external_"+std::to_string(externalId)+"_"+std::string(port.name);
                        const bool input=port.direction==ArgumentDirection::In;
                        auto value=signal(internal);
                        if(!input) {
                            auto drive=graph.wire(width(port.getType()),name,"input");
                            graph.connect(value,drive);value=drive;
                        }
                        graph.ports.push_back({name,value,!input});
                        externalPorts.push_back({externalId,module,instance.getHierarchicalPath(),std::string(port.name),name,input,width(port.getType())});
                    }
                    if (port.direction == ArgumentDirection::In) graph.connect(signal(internal),expr(*expression));
                    else if (port.direction == ArgumentDirection::Out) {
                        auto target = expression;
                        if (target->kind == ExpressionKind::Assignment) target = &target->as<AssignmentExpression>().left();
                        assign(*target,resize(signal(internal),width(*target->type),port.getType().isSigned()),false);
                        finish(false); clear();
                    } else fail("bidirectional instance port unsupported");
                }
            } else if(symbol->kind==SymbolKind::Net) {
                const auto& net=symbol->as<NetSymbol>();
                graph.connect(signal(net),resize(expr(*net.getInitializer()),width(net.getType()),net.getType().isSigned()));
            } else if (symbol->kind == SymbolKind::ContinuousAssign) {
                expr(symbol->as<ContinuousAssignSymbol>().getAssignment());
                continuousTargets.insert(written.begin(), written.end());
                finish(false);
            } else {
                auto& block = symbol->as<ProceduralBlockSymbol>();
                if (block.isFromAssertion) fail("assertion process requires synthesis guard");
                if (block.procedureKind == ProceduralBlockKind::Initial) { initialCheck(block.getBody()); continue; }
                if (block.procedureKind == ProceduralBlockKind::Final)
                    fail("initial/final process unsupported",block.getBody().sourceRange);
                const Statement* body = &block.getBody();
                bool sequential = false; Value enable{1};
                if (body->kind == StatementKind::Timed) {
                    auto& timed = body->as<TimedStatement>();
                    if (timed.timing.kind != TimingControlKind::ImplicitEvent) { sequential=true; enable=trigger(timed.timing); }
                    body = &timed.stmt;
                }
                sequentialProcess=sequential;processEnable=enable;
                statement(*body); finish(sequential,enable);
            }
        }
        for (const auto* variable : initializers) {
            const auto& initializer = *variable->getInitializer();
            if (signals.count(variable) || ram.count(variable) || !pureIntegralExpression(initializer))
                fail("hardware declaration initializer unsupported", initializer.sourceRange);
        }
        auto unbound = [&](Bit bit) {
            return bit > 1 && graph.nodes[Graph::owner(bit)].op == "wire" && graph.resolve(bit) == bit;
        };
        // A constant write enable can erase every update of a declared
        // register. Keep its power-up value under the graph's two-state model.
        for (const auto* symbol : nonblockingRegisters) {
            const auto storage = signals.find(symbol);
            if (storage == signals.end()) continue;
            const auto& bits = storage->second;
            for (size_t first = 0; first < bits.size();) {
                if (!unbound(bits[first])) { ++first; continue; }
                auto last = first + 1;
                while (last < bits.size() && unbound(bits[last])) ++last;
                auto stable = graph.wire(unsigned(last - first), symbol->getHierarchicalPath(), "state");
                graph.connect(slice(bits, first, unsigned(last - first)), stable);
                first = last;
            }
        }
        // Bits outside all continuous assignments retain their undriven SV
        // value, represented as zero in this two-state backend. Preserve the
        // diagnostic for entirely undriven signals and procedural feedback.
        size_t undriven = 0;
        for (const auto* symbol : continuousTargets) {
            const auto& bits = signals.at(symbol);
            if (std::all_of(bits.begin(), bits.end(), unbound)) continue;
            for (auto bit : bits) if (unbound(bit)) {
                graph.aliases.emplace(bit, 0);
                ++undriven;
            }
        }
        if (undriven)
            std::cerr << "hdlcpp native graph: represented " << undriven
                      << " undriven bits of partially assigned signals as zero\n";
        lowerBankedRam();
        graph.writeCpp(output);
        std::ofstream ports(output+".ports.tsv");
        for(const auto& port:graph.ports)ports<<port.name<<'\t'<<port.bits.size()<<'\t'<<port.input<<'\n';
        if(!externalPorts.empty()) {
            std::ofstream metadata(output+".externals.tsv");
            for(const auto& p:externalPorts)metadata<<p.instance<<'\t'<<p.module<<'\t'<<p.path<<'\t'<<p.port<<'\t'<<p.pin<<'\t'<<p.input<<'\t'<<p.bits<<'\n';
        }
    }
};

inline int run(int argc, char** argv) {
    try {
        bool preserve=false;
        for(int i=2;i<argc;++i)preserve|=std::string_view(argv[i])=="--preserve-synthesis";
        if(preserve) {
            std::string output;
            std::vector<std::string> base;
            for(int i=0;i<argc;++i) {
                std::string arg=argv[i];
                if(arg=="--preserve-synthesis")continue;
                if(arg=="--output") {
                    if(++i==argc)throw std::runtime_error("missing output path");
                    output=argv[i];continue;
                }
                if(arg=="-DSYNTHESIS" || arg.starts_with("-DSYNTHESIS=") || arg=="-USYNTHESIS" ||
                   ((arg=="-D" || arg=="-U") && i+1<argc &&
                     (std::string_view(argv[i+1])=="SYNTHESIS" || std::string_view(argv[i+1]).starts_with("SYNTHESIS="))))
                    throw std::runtime_error("--preserve-synthesis selects both branches; omit explicit SYNTHESIS defines/undefines");
                base.push_back(std::move(arg));
            }
            if(output.empty() || std::filesystem::exists(output))throw std::runtime_error("--output must name a new C++ file");
            auto read=[](const std::string& path) {
                std::ifstream f(path);if(!f)throw std::runtime_error("cannot read branch output: "+path);
                return std::string(std::istreambuf_iterator<char>(f),{});
            };
            for(bool synthesis:{true,false}) {
                auto args=base;args.push_back(synthesis?"-DSYNTHESIS":"-USYNTHESIS");
                args.push_back("--output");args.push_back(output+(synthesis?".synthesis.cc":".simulation.cc"));
                std::vector<char*> pointers;for(auto& arg:args)pointers.push_back(arg.data());
                if(int status=run(int(pointers.size()),pointers.data()))return status;
            }
            for(const std::string suffix:{".ports.tsv",".externals.tsv"}) {
                auto synth=output+".synthesis.cc"+suffix,sim=output+".simulation.cc"+suffix;
                bool left=std::filesystem::exists(synth),right=std::filesystem::exists(sim);
                if(left!=right || (left && read(synth)!=read(sim)))
                    throw std::runtime_error("SYNTHESIS and simulation branches have different interfaces: "+suffix);
                if(left)std::filesystem::copy_file(sim,output+suffix);
            }
            std::ofstream combined(output);
            combined<<"// Both SystemVerilog SYNTHESIS alternatives were independently elaborated.\n"
                    <<"#ifdef SYNTHESIS\n"<<read(output+".synthesis.cc")
                    <<"\n#else\n"<<read(output+".simulation.cc")<<"\n#endif\n";
            if(!combined)throw std::runtime_error("cannot write dual-branch conversion");
            return 0;
        }
        std::string output;
        std::set<std::string> external;
        std::vector<const char*> args{argv[0]};
        for (int index=2; index<argc; ++index) {
            if (std::string_view(argv[index]) == "--output") {
                if (++index == argc) throw std::runtime_error("missing output path");
                output=argv[index];
            } else if(std::string_view(argv[index])=="--external-module") {
                if(++index==argc)throw std::runtime_error("missing external module name");
                external.insert(argv[index]);
            } else args.push_back(argv[index]);
        }
        if (output.empty() || std::filesystem::exists(output)) throw std::runtime_error("--output must name a new C++ file");
        driver::Driver driver;
        driver.addStandardArgs();
        if (!driver.parseCommandLine(int(args.size()),args.data()) || !driver.processOptions() || !driver.parseAllSources()) return 1;
        auto compilation = driver.createCompilation();
        driver.reportCompilation(*compilation,true);
        if (!driver.reportDiagnostics(true)) return 1;
        auto& root = compilation->getRoot();
        if (root.topInstances.size() != 1) throw std::runtime_error("native graph requires exactly one --top");
        Lowering(*root.topInstances[0],std::move(external)).run(output);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "hdlcpp native graph: " << error.what() << '\n'; return 1;
    }
}
}
