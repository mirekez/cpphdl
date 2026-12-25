#include "TestRunner.h"

using namespace test;

int main(int argc, char **argv) try {
    require(argc == 3 || argc == 4, "expected firtool, fixture and optional cpphdl");
    Workspace temp;
    const auto &dir = temp.path;
    std::string fixture = argv[2];
    auto generated = dir / "generated";
    run({argv[1], "--split-cpphdl", "-o=" + generated.string(), tests / (fixture + ".fir")});
    auto check = tests / (fixture + "Checks.cpp");
    auto headers = "-I" + generated.string();
    if (fixture == "ExternalParameters") {
        run({compiler, "-std=c++17", include, headers, check, "-o", dir / "check"});
        run({dir / "check"});
        return 0;
    }
    require(fixture == "WideMultiply" && argc == 4, "wide multiply needs cpphdl");
    run({compiler, "-std=c++23", "-O2", include, headers, check, "-o", dir / "plain"});
    run({dir / "plain"});
    run({argv[3], "--lower-cpp-graph", tests / "WideMultiplyPartition.cpp",
         dir / "module.graph", "cpphdl_top", "--", "-std=c++23", "-O2", include, headers});
    run({compiler, "-std=c++23", "-O2", include, tests / "WideMultiplyEmit.cpp", "-o", dir / "emit"});
    run({dir / "emit", dir / "module.graph", dir / "model.h"});
    run({compiler, "-std=c++23", "-O2", include, headers, "-I" + dir.string(),
         "-DCHECK_NATIVE", check, "-o", dir / "native"});
    run({dir / "native"});
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
