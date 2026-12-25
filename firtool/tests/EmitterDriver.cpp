#include "circt/Conversion/Exportcpphdl.h"
#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "circt/Dialect/Seq/SeqDialect.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Diagnostics.h"
#include "mlir/Parser/Parser.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/raw_ostream.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::string read(const fs::path &path) {
    auto buffer = llvm::MemoryBuffer::getFile(path.string());
    if (!buffer)
        throw std::runtime_error(path.string() + ": " + buffer.getError().message());
    return (*buffer)->getBuffer().str();
}

static void run(const std::vector<std::string> &args) {
    std::vector<llvm::StringRef> refs(args.begin(), args.end());
    std::string error;
    int status = llvm::sys::ExecuteAndWait(args.front(), refs, std::nullopt, {}, 0, 0, &error);
    if (status != 0)
        throw std::runtime_error(args.front() + " failed (" + std::to_string(status) + ") " + error);
}

// Cross the exporter's 64-operand chunk boundary twice, MSB first.
static std::string concatModule() {
    std::string operands, types;
    for (int bit = 129; bit >= 0; --bit) {
        if (bit != 129) {
            operands += ", ";
            types += ", ";
        }
        bool one = bit == 0 || bit == 7 || bit == 31 || bit == 63 ||
                   bit == 65 || bit == 97 || bit == 129;
        operands += one ? "%one" : "%zero";
        types += "i1";
    }
    return "\nhw.module @WideConcat(in %zero : i1, in %one : i1, out value : i130) {\n"
           "  %result = comb.concat " + operands + " : " + types +
           "\n  hw.output %result : i130\n}\n";
}

static void checkRejection(mlir::MLIRContext &context, llvm::StringRef ir,
                           const fs::path &dir, llvm::StringRef expected) {
    auto module = mlir::parseSourceString<mlir::ModuleOp>(ir, &context);
    if (!module)
        throw std::runtime_error("invalid negative test input");
    std::string diagnostic;
    mlir::ScopedDiagnosticHandler handler(&context, [&](mlir::Diagnostic &d) {
        diagnostic += d.str();
    });
    for (bool split : {false, true}) {
        diagnostic.clear();
        auto result = split ? circt::exportSplitcpphdl(*module, dir.string())
                            : circt::exportcpphdl(*module, llvm::nulls());
        if (mlir::succeeded(result) || !llvm::StringRef(diagnostic).contains(expected))
            throw std::runtime_error(std::string(split ? "split" : "single") +
                ": expected rejection containing " + expected.str() + ", got: " + diagnostic);
    }
}

static void checkLayout(mlir::ModuleOp module, const fs::path &dir, bool split) {
    llvm::outs() << "Checking " << dir.filename().string() << " output\n";
    llvm::outs().flush();
    fs::create_directory(dir);
    auto binary = (dir / "check").string();
    std::vector<std::string> command{
        CPPHDL_CMAKE_CXX_COMPILER, "-std=c++17", "-fno-strict-aliasing",
        "-I" CPPHDL_SOURCE_DIR "/include", "-I" + dir.string(),
        CPPHDL_SOURCE_DIR "/firtool/tests/EmitterChecks.cpp", "-o", binary};
    std::string product;
    if (split) {
        if (mlir::failed(circt::exportSplitcpphdl(module, dir.string())))
            throw std::runtime_error("split export failed");
        product = read(dir / "Multiply.cpp");
        command.emplace_back("-DSPLIT_OUTPUT");
        for (const auto &file : fs::directory_iterator(dir))
            if (file.path().extension() == ".cpp")
                command.push_back(file.path().string());
    } else {
        llvm::raw_string_ostream stream(product);
        if (mlir::failed(circt::exportcpphdl(module, stream)))
            throw std::runtime_error("single-file export failed");
        std::ofstream header(dir / "Emitter.h");
        header << product;
        header.close();
        if (!header)
            throw std::runtime_error("cannot write Emitter.h");
    }
    if (product.find("firtool_cpphdl::multiply<128>") == std::string::npos ||
        product.find("cpphdl::reduce_xor(") == std::string::npos)
        throw std::runtime_error("missing multiply or parity lowering");
    run(command);
    run({binary});
}

int main() try {
    llvm::SmallString<128> path;
    if (auto error = llvm::sys::fs::createUniqueDirectory("cpphdl-emitter", path))
        throw std::runtime_error(error.message());
    auto cleanup = llvm::make_scope_exit([&] { llvm::sys::fs::remove_directories(path); });
    fs::path base(path.str().str());

    mlir::MLIRContext context;
    context.loadDialect<circt::hw::HWDialect, circt::comb::CombDialect, circt::seq::SeqDialect>();
    auto ir = read(CPPHDL_SOURCE_DIR "/firtool/tests/Emitter.mlir") + concatModule();
    auto module = mlir::parseSourceString<mlir::ModuleOp>(ir, &context);
    if (!module)
        return 1;
    checkLayout(*module, base / "single", false);
    checkLayout(*module, base / "split", true);

    // Change only the second instance's capacity, keeping the IR well-typed.
    const std::string capacity = "123456789012345678901234567890";
    ir.replace(ir.rfind(capacity), capacity.size(), "7");
    checkRejection(context, ir, base / "conflict", "bindings differ");
    checkRejection(context, "hw.module.extern @Unbound<DEPTH: i32>()",
                   base / "unbound", "concrete integer or string value");
    llvm::outs() << "PASS: single and split extern parameter diagnostics\n";
} catch (const std::exception &error) {
    llvm::errs() << "Emitter test: " << error.what() << '\n';
    return 1;
}
