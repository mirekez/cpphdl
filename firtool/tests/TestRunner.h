#pragma once

#include "llvm/ADT/SmallString.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Program.h"
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace test {
namespace fs = std::filesystem;
using Args = std::vector<std::string>;
inline const fs::path root = CPPHDL_SOURCE_DIR;
inline const fs::path tests = root / "firtool/tests";
inline const std::string include = "-I" CPPHDL_SOURCE_DIR "/include";
inline const std::string compiler = CPPHDL_CMAKE_CXX_COMPILER;

struct Workspace {
    fs::path path;
    Workspace() {
        llvm::SmallString<128> temp;
        if (auto ec = llvm::sys::fs::createUniqueDirectory("cpphdl-firtool", temp))
            throw std::runtime_error(ec.message());
        path = temp.str().str();
    }
    ~Workspace() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Workspace(const Workspace &) = delete;
};

inline std::string read(const fs::path &path) {
    auto buffer = llvm::MemoryBuffer::getFile(path.string());
    if (!buffer)
        throw std::runtime_error(path.string() + ": " + buffer.getError().message());
    return (*buffer)->getBuffer().str();
}

inline void require(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}

inline int execute(const Args &args, const std::string &log = {}) {
    std::vector<llvm::StringRef> refs(args.begin(), args.end());
    std::vector<std::optional<llvm::StringRef>> redirects;
    if (!log.empty())
        redirects = {std::nullopt, log, log};
    std::string error;
    int status = llvm::sys::ExecuteAndWait(args.front(), refs, std::nullopt, redirects, 0, 0, &error);
    require(status >= 0, args.front() + ": " + error);
    return status;
}

inline void run(const Args &args) {
    int status = execute(args);
    require(status == 0, args.front() + " failed (" + std::to_string(status) + ")");
}
} // namespace test
