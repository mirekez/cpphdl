#include "TestRunner.h"
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace test;

static void expect(const std::string &text, const std::string &fragment, bool present = true) {
    require((text.find(fragment) != std::string::npos) == present,
            (present ? "missing: " : "unexpected: ") + fragment);
}

static void reject(const Args &args, const fs::path &log, const std::string &diagnostic, int code = 0) {
    int status = execute(args, log);
    auto output = read(log);
    require(code ? status == code : status != 0, "expected rejection: " + diagnostic + "\n" + output);
    expect(output, diagnostic);
}

static Args sanitizers(const fs::path &dir) {
    const char *setting = std::getenv("CPPHDL_TEST_SANITIZERS");
    std::string requested = setting ? setting : "auto";
    if (requested == "none") {
        std::cerr << "Sanitizers explicitly disabled by CPPHDL_TEST_SANITIZERS=none\n";
        return {};
    }
    Args flags{"-fsanitize=" + (requested == "auto" ? "address,undefined" : requested),
               "-fno-sanitize-recover=all"};
    if (requested == "auto") {
        std::ofstream(dir / "probe.cpp") << "int main() {}\n";
        run({compiler, flags[0], flags[1], dir / "probe.cpp", "-o", dir / "probe"});
        auto log = dir / "probe.log";
        if (execute({dir / "probe"}, log)) {
            auto message = read(log);
            require(message.find("RTLD_DEEPBIND") != std::string::npos &&
                    message.find("incompatible with sanitizer runtime") != std::string::npos, message);
            std::cerr << "ASan conflicts with RTLD_DEEPBIND, using UBSan only\n";
            flags[0] = "-fsanitize=undefined";
        }
    }
    return flags;
}

int main(int argc, char **argv) try {
    require(argc == 4, "expected partitioner, cpphdl and thread count");
    Workspace temp;
    const auto &dir = temp.path;
    auto fixtures = tests / "partitions";
    auto source = fixtures / "source";
    auto parts = dir / "parts";
    auto plan = parts / "link.plan";
    auto log = dir / "output.log";
    auto linker = dir / "link";
    auto model = dir / "model.h";
    auto hostModel = dir / "host-model.h";
    std::string threads = argv[3];
    setenv("CPPHDL_OPTIMIZE_THREADS", argv[3], 1);
    unsetenv("CPPHDL_BALANCE_LANES");
    unsetenv("TEST_UNSTABLE_HOST");

    auto partition = [&](const std::string &top, const std::string &host = "") {
        Args args{argv[1], "--source", source, "--output", parts, "--top", top,
                  "--cpphdl", argv[2], "--include", root / "include", "--jobs", "2"};
        if (!host.empty())
            args.insert(args.end(), {"--combinational-host", host});
        return args;
    };
    auto compile = [&](const fs::path &input, const fs::path &output, Args options = {}) {
        Args args{compiler, "-std=c++23", "-O2", "-pthread", include, "-I" + source.string(),
                  "-I" + dir.string(), input, "-o", output};
        args.insert(args.end(), options.begin(), options.end());
        run(args);
    };
    auto link = [&](const fs::path &header, Args options = {}) {
        Args args{linker, plan, header, "2"};
        args.insert(args.end(), options.begin(), options.end());
        run(args);
        return read(header);
    };

    run(partition("Parent"));
    auto cached = partition("Parent");
    cached.insert(cached.end(), {"--module", "Leaf"});
    require(execute(cached, log) == 0, "cached lowering failed");
    expect(read(log), "Reusing Leaf");
    auto linkSource = root / "tools/cpphdl-graph-link.cpp";
    compile(linkSource, linker, {"-O1"});
    auto invalid = dir / "invalid.h";
    for (const char *value : {"", "2", "true", "-1"}) {
        setenv("CPPHDL_BALANCE_LANES", value, 1);
        reject({linker, dir / "missing.plan", invalid}, log, "CPPHDL_BALANCE_LANES must be 0 or 1");
        require(!fs::exists(invalid), "invalid lane balance produced output");
    }
    unsetenv("CPPHDL_BALANCE_LANES");
    reject({linker, plan, invalid, "--owned-memories", "--no-memoize-deltas"},
           log, "--owned-memories requires delta memoization");
    require(!fs::exists(invalid), "invalid memory ownership produced output");

    auto checkHierarchy = [&] {
        compile(fixtures / "check.cpp", dir / "check", {"-DPARTITION_REFERENCE_TEST"});
        run({dir / "check"});
    };
    auto header = link(model);
    expect(header, "__cpphdl_delta_memoization = true");
    expect(header, "__cpphdl_write_tracking = true");
    expect(header, "__cpphdl_owned_memories = false");
    expect(header, "__cpphdl_cached_next_words = 0;", false);
    expect(header, "struct __cpphdl_Dirty");
    expect(header, "alignas(64) std::array<__cpphdl_Dirty,", threads != "1");
    if (threads != "1")
        expect(header, "__cpphdl_thread_count = " + threads + ";");
    checkHierarchy();
    header = link(model, {"--no-memoize-deltas"});
    expect(header, "__cpphdl_owned_memories = false");
    expect(header, "__cpphdl_delta_memoization = false");
    expect(header, "__cpphdl_write_tracking = false");
    expect(header, "__cpphdl_cached_next_words = 0;");
    checkHierarchy();
    header = link(model, {"--owned-memories", "--memoize-deltas"});
    expect(header, "__cpphdl_owned_memories = true");
    expect(header, "__cpphdl_delta_memoization = true");
    checkHierarchy();

    run(partition("HostTop"));
    auto checkHost = [&] {
        compile(fixtures / "host-check.cpp", dir / "host-check");
        run({dir / "host-check"});
    };
    link(hostModel);
    checkHost();
    auto defaults = link(hostModel, {"3"});
    expect(defaults, "__cpphdl_host_overlap");
    expect(defaults, "__cpphdl_delta_memoization = true");
    require(link(hostModel, {"3", "--memoize-deltas"}) == defaults, "memoization changed default model");
    checkHost();
    setenv("CPPHDL_BALANCE_LANES", "0", 1);
    require(link(hostModel, {"3"}) == defaults, "disabled balancing changed default model");
    setenv("CPPHDL_BALANCE_LANES", "1", 1);
    expect(link(hostModel, {"3"}), "__cpphdl_host_overlap", false);
    unsetenv("CPPHDL_BALANCE_LANES");
    checkHost();
    header = link(hostModel, {"3", "--owned-memories", "--branchless-chunk-deltas",
                              "--scope-tasks", "--no-host-overlap"});
    expect(header, "__cpphdl_host_overlap", false);
    expect(header, "__cpphdl_thread_count = 3;");
    expect(header, "__cpphdl_dispatch_policy");
    checkHost();

    // Use Rocket's actual scheduling preset, including its threaded options.
    run(partition("TestHarness", "CombHost"));
    setenv("ROCKET64_NATIVE_SCHEDULE", "auto", 1);
    Args preset{"/bin/bash", "-euc", R"(source "$1"; rocket_native_config "$2"; printf "%s\n" "${rocket_graph_options[@]}")",
                "test", root / "firtool/.native-graph-common.sh", threads};
    require(execute(preset, log) == 0, "Rocket preset failed");
    std::istringstream input(read(log));
    Args options;
    for (std::string option; std::getline(input, option);)
        options.push_back(option);
    header = link(model, options);
    expect(header, "__cpphdl_owned_memories = true");
    expect(header, "__cpphdl_write_tracking = true");
    expect(header, "__cpphdl_host_overlap", false);
    compile(parts / "runner.cpp", dir / "comb-check");
    run({dir / "comb-check", "unused.riscv"});
    setenv("TEST_UNSTABLE_HOST", "1", 1);
    reject({dir / "comb-check", "unused.riscv"}, log, "combinational host boundary did not settle", 2);
    unsetenv("TEST_UNSTABLE_HOST");
    reject(partition("TestHarness", "MissingHost"), log, "unknown combinational host type(s): MissingHost");

    // Child assertions must fail before commit and respect their parent's enable.
    compile(fixtures / "assertions-emit.cpp", dir / "emit", {"-O1"});
    run({dir / "emit", dir});
    std::ofstream(dir / "assertions.plan")
        << "part \"root\" " << (dir / "assert-parent.graph") << " \"\" \"\"\n"
        << "part \"root.sink\" " << (dir / "assert-child.graph") << " \"root\" \"sink\"\n";
    auto flags = sanitizers(dir);
    flags.insert(flags.end(), {"-O1", "-g"});
    compile(linkSource, dir / "checked-link", flags);
    for (bool balanced : {false, true}) {
        Args args{dir / "checked-link", dir / "assertions.plan", dir / "assert-model.h", "2"};
        if (balanced) {
            setenv("CPPHDL_BALANCE_LANES", "1", 1);
            args.emplace_back("3");
        }
        run(args);
        compile(fixtures / "assertions-check.cpp", dir / "assertions-check");
        run({dir / "assertions-check"});
    }
    std::cout << "PASS: partitioned hierarchy, host snapshots, settling, assertions and rollback\n";
} catch (const std::exception &error) {
    std::cerr << "Graph partition test: " << error.what() << '\n';
    return 1;
}
