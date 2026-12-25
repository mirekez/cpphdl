// Lower split firtool C++HDL modules at explicit hierarchy boundaries.
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/SHA256.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>
#include <syncstream>

namespace fs = std::filesystem;
namespace cl = llvm::cl;
namespace {
cl::OptionCategory options("Partition options");
cl::opt<std::string> sourceArg("source", cl::Required, cl::desc("Split C++HDL directory"), cl::cat(options));
cl::opt<std::string> outputArg("output", cl::Required, cl::desc("Graph partition directory"), cl::cat(options));
cl::opt<std::string> compiler("cpphdl", cl::Required, cl::desc("C++HDL compiler"), cl::cat(options));
cl::opt<std::string> includeArg("include", cl::Required, cl::desc("C++HDL include directory"), cl::cat(options));
cl::opt<std::string> top("top", cl::init("TestHarness"), cl::cat(options));
cl::list<std::string> modules("module", cl::desc("Only lower this module (repeatable)"), cl::cat(options));
cl::list<std::string> combinational("combinational-host", cl::desc("External type with an eval callback"), cl::cat(options));
cl::opt<int> jobs("jobs", cl::init(1), cl::cat(options));

struct Port {
    std::string width, name, direction;
    bool input() const { return direction == "input"; }
};
struct Child {
    std::string type, name;
};
struct Module {
    std::string name;
    std::vector<Port> ports;
    std::vector<Child> children;
    bool external;
};
using Catalog = std::map<std::string, Module>;
struct Host {
    std::string path;
    const Module &module;
    size_t index;
    std::string id() const { return "h" + std::to_string(index); }
};

auto load(const fs::path &path) {
    auto data = llvm::MemoryBuffer::getFile(path.string());
    if (!data)
        throw std::runtime_error(path.string() + ": " + data.getError().message());
    return std::move(*data);
}

void write(const fs::path &path, const std::string &text) {
    std::ofstream out(path);
    out << text;
    out.close();
    if (!out)
        throw std::runtime_error("cannot write " + path.string());
}

std::vector<fs::path> files(const fs::path &dir, bool headersOnly) {
    std::vector<fs::path> paths;
    for (const auto &entry : fs::directory_iterator(dir)) {
        auto ext = entry.path().extension();
        if (ext == ".h" || (!headersOnly && (ext == ".cpp" || ext == ".cc")))
            paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

Catalog scan(const fs::path &source) {
    const std::regex port(R"(_PORT\(cpphdl::logic<(\d+)>\)\s+(\w+);\s*// (input|output))");
    const std::regex child(R"(^\s*(\w+)\*\s+(inst_\w+);)", std::regex::multiline);
    Catalog catalog;
    for (const auto &path : files(source, true)) {
        auto name = path.stem().string();
        auto text = load(path)->getBuffer().str();
        if (text.find("class " + name + " : public cpphdl::Module") == std::string::npos)
            continue;
        Module m{name, {}, {}, text.find("cpphdlExternalState;") != std::string::npos};
        for (std::sregex_iterator i(text.begin(), text.end(), port); i != std::sregex_iterator(); ++i)
            m.ports.push_back({(*i)[1], (*i)[2], (*i)[3]});
        for (std::sregex_iterator i(text.begin(), text.end(), child); i != std::sregex_iterator(); ++i)
            m.children.push_back({(*i)[1], (*i)[2]});
        catalog.emplace(name, std::move(m));
    }
    return catalog;
}

void stub(const Module &child, const fs::path &dir) {
    std::ostringstream out;
    out << "#pragma once\n#include \"cpphdl_support.h\"\nclass " << child.name
        << " : public cpphdl::Module { public:\n";
    for (const auto &p : child.ports)
        out << "_PORT(cpphdl::logic<" << p.width << ">) " << p.name << ";\n";
    out << R"(cpphdl::reg<cpphdl::logic<1>> __graph_enable, __graph_reset;
void _assign() {}
void _work(bool reset) { __graph_enable._next = 1; __graph_reset._next = reset; }
void _strobe() { __graph_enable.strobe(); __graph_reset.strobe(); }
};
)";
    write(dir / (child.name + ".h"), out.str());
}

void seed(const Module &m, const Catalog &catalog, const fs::path &source, const fs::path &dir) {
    fs::create_directories(dir);
    auto impl = load(source / (m.name + ".cpp"));
    auto header = load(source / (m.name + ".h"))->getBuffer().str();
    for (size_t pos = 0; (pos = header.find("private:", pos)) != std::string::npos;)
        header.replace(pos, 8, "public:");
    write(dir / (m.name + ".h"), header);
    write(dir / (m.name + ".cpp"), impl->getBuffer().str());

    // Child ports reverse direction at the partition boundary.
    std::ostringstream out, bindings, outputs;
    out << "#include \"" << m.name << ".cpp\"\nclass GraphPartition : public cpphdl::Module { public:\n"
        << m.name << " dut;\n";
    auto bind = [&](const Port &p, const std::string &prefix, const std::string &access, bool input) {
        auto pin = prefix + p.name + (input ? "_in" : "_out");
        out << "_PORT(cpphdl::logic<" << p.width << ">) " << pin << ";\n";
        if (input)
            bindings << access << p.name << " = _ASSIGN(" << pin << "());\n";
        else
            outputs << pin << " = _ASSIGN(" << access << p.name << "());\n";
    };
    for (const auto &p : m.ports)
        bind(p, "r_", "dut.", p.input());
    std::set<std::string> written;
    std::map<std::string, unsigned> calls;
    const std::regex work(R"(\b(inst_\w+)->_work\()");
    auto text = impl->getBuffer();
    for (std::cregex_iterator i(text.begin(), text.end(), work); i != std::cregex_iterator(); ++i)
        ++calls[(*i)[1]];
    for (const auto &child : m.children) {
        if (calls[child.name] != 1)
            throw std::runtime_error(m.name + ": expected one work call for " + child.name);
        const auto &type = catalog.at(child.type);
        if (written.insert(child.type).second)
            stub(type, dir);
        for (const auto &p : type.ports)
            bind(p, "c_" + child.name + "_", "dut." + child.name + "->", !p.input());
    }
    out << "void _assign() {\n" << bindings.str() << "dut._assign();\n" << outputs.str()
        << "}\nvoid _work(bool reset) {\n";
    for (const auto &child : m.children)
        out << "dut." << child.name << "->__graph_enable._next = 0;\n"
            << "dut." << child.name << "->__graph_reset._next = 0;\n";
    out << "dut._work(reset);\n}\nvoid _strobe() { dut._strobe(); }\n};\nextern GraphPartition cpphdl_top;\n";
    write(dir / "partition.cc", out.str());
}

std::vector<Host> plan(const Catalog &catalog, const fs::path &output) {
    std::ostringstream lines;
    std::vector<Host> hosts;
    auto visit = [&](auto &self, const Module &m, const std::string &path,
                     const std::string &parent, const std::string &member) -> void {
        auto target = m.external ? m.name : (output / m.name / "module.graph").string();
        lines << (m.external ? "host " : "part ") << std::quoted(path) << ' ' << std::quoted(target)
              << ' ' << std::quoted(parent) << ' ' << std::quoted(member) << '\n';
        if (m.external) {
            hosts.push_back({path, m, hosts.size()});
            for (const auto &p : m.ports)
                lines << "pin " << p.direction << ' ' << std::quoted(p.name) << ' ' << p.width << '\n';
        } else {
            for (const auto &child : m.children)
                self(self, catalog.at(child.type), path + "." + child.name, path, child.name);
        }
    };
    visit(visit, catalog.at(top), "top", "", "");
    write(output / "link.plan", lines.str());
    std::string json;
    llvm::raw_string_ostream stream(json);
    llvm::json::OStream os(stream, 2);
    os.array([&] {
        for (const auto &h : hosts)
            os.object([&] {
                os.attribute("path", h.path);
                os.attribute("type", h.module.name);
                os.attributeArray("ports", [&] {
                    for (const auto &p : h.module.ports)
                        os.object([&] {
                            os.attribute("width", std::stoul(p.width));
                            os.attribute("name", p.name);
                            os.attribute("direction", p.direction);
                        });
                });
                os.attribute("index", h.index);
            });
    });
    write(output / "hosts.json", json + "\n");
    return hosts;
}

// The stock Chipyard runtime leaves plusarg readers at their initial value
// and implements each digital pad as a one-bit enabled transfer.
bool rocketHost(const Host &h, std::ostream &init, std::ostream &afterStep) {
    const auto &name = h.module.name;
    const auto &ports = h.module.ports;
    auto id = h.id();
    auto field = "graph." + id + "_";
    static const std::regex reader("plusarg_reader(_[0-9]+)?");
    if (ports.size() == 1 && !ports[0].input() && ports[0].name == "out" && std::regex_match(name, reader)) {
        init << name << " " << id << ";\n" << id << "._assign();\n"
             << "pack(" << field << "out, " << id << ".out());\n";
        return true;
    }
    bool input = name == "GenericDigitalInIOCell";
    if (!input && name != "GenericDigitalOutIOCell")
        return false;
    auto port = [&](const char *key, bool isInput) {
        return std::any_of(ports.begin(), ports.end(), [&](const Port &p) {
            return p.name == key && p.width == "1" && p.input() == isInput;
        });
    };
    auto data = input ? "pad" : "o";
    auto enable = input ? "ie" : "oe";
    auto result = input ? "i" : "pad";
    if (ports.size() != 3 || !port(data, true) || !port(enable, true) || !port(result, false))
        return false;
    // Don't change graph inputs while overlapping workers may still read them.
    afterStep << "if(graph.host_control_" << h.index << "_enable[0]) " << field << result
              << "[0] = " << field << enable << "[0] & " << field << data << "[0];\n";
    return true;
}

void runner(const std::vector<Host> &hosts, const fs::path &output) {
    std::set<std::string> types, comb(combinational.begin(), combinational.end());
    for (const auto &h : hosts)
        types.insert(h.module.name);
    std::vector<std::string> unknown;
    std::set_difference(comb.begin(), comb.end(), types.begin(), types.end(), std::back_inserter(unknown));
    if (!unknown.empty())
        throw std::runtime_error("unknown combinational host type(s): " + llvm::join(unknown, ", "));

    const char *fast = std::getenv("CPPHDL_ROCKET64_FAST_HOSTS");
    bool rocket = fast && std::string_view(fast) == "1" && comb.empty();
    std::ostringstream out, pack, unpack, combInputs, evaluate, tick, afterStep;
    if (rocket)
        out << "// CPPHDL_ROCKET64_FAST_HOSTS\n";
    out << R"cpp(#include "model.h"
#include "cpphdl_runtime.h"
#include "cpphdl_support.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
)cpp";
    for (const auto &name : types)
        out << "#include \"" << name << ".h\"\n";
    if (!comb.empty())
        out << R"cpp(#include "cpphdl_external_models.h"
#include <limits>
#include <stdexcept>
)cpp";
    out << R"cpp(#include <cpphdl_graph_ports.h>
using cpphdl::graph_runtime::pack;
using cpphdl::graph_runtime::unpack;
long _system_clock = 0;
int main(int argc, char** argv) {
if(argc<2) { std::fprintf(stderr,"usage: %s program.riscv [FESVR options]\n",argv[0]); return 2; }
std::vector<std::string> storage(argv,argv+argc); storage.emplace_back(std::string("+loadmem=")+argv[1]);
std::vector<char*> arguments; for(auto& s:storage) arguments.push_back(s.data());
firtool_cpphdl_runtime::configure(arguments.size(),arguments.data());
auto allocation = std::make_unique<cpphdl_native::Model>(); auto& graph = *allocation;
)cpp";
    for (const auto &h : hosts) {
        if (rocket && rocketHost(h, out, afterStep))
            continue;
        auto id = h.id();
        bool settle = comb.contains(h.module.name);
        out << h.module.name << " " << id << ";\n";
        if (settle)
            evaluate << "firtool_cpphdl_external::eval(" << id << ");\n";
        for (const auto &p : h.module.ports) {
            auto local = id + "_" + p.name;
            auto port = id + "." + p.name;
            auto field = "graph." + local;
            if (p.input()) {
                out << "cpphdl::logic<" << p.width << "> " << local << "=0;\n"
                    << port << " = [&]() { return &" << local << "; };\n";
                auto line = "unpack(" + local + ", " + field + ");\n";
                unpack << line;
                if (settle)
                    combInputs << line;
            } else {
                auto line = "pack(" + field + ", " + port + "());";
                pack << line << '\n';
                if (settle)
                    evaluate << "{ auto old=" << field << "; " << line << " changed |= old != " << field << "; }\n";
            }
        }
        out << id << "._assign();\n";
        auto control = "graph.host_control_" + std::to_string(h.index);
        tick << "if(" << control << "_enable[0]) " << id << "._work(" << control << "_work_reset[0]);\n"
             << id << "._strobe();\n";
    }
    out << R"cpp(uint64_t limit=50000000, progress=0;
if(auto* s=std::getenv("CPPHDL_MAX_CYCLES")) limit=std::strtoull(s,nullptr,0);
if(auto* s=std::getenv("CPPHDL_PROGRESS_CYCLES")) progress=std::strtoull(s,nullptr,0);
try { for(uint64_t cycle=0;cycle<limit;++cycle) {
++_system_clock; graph.r_clock[0]=1; graph.r_reset[0]=cycle<10;
)cpp";
    // Use distinct cache epochs for settling without advancing host state.
    if (!comb.empty())
        out << R"cpp(const long clock_epoch=_system_clock;
static long settle_epoch=-2;
if(settle_epoch < std::numeric_limits<long>::min()+32)
throw std::runtime_error("combinational host cache epochs exhausted");
bool settled=false; for(unsigned pass=0;pass<16;++pass) {
_system_clock=--settle_epoch;
)cpp" << pack.str() << "graph.evaluate<false>();\n" << combInputs.str()
            << "_system_clock=--settle_epoch; bool changed=false;\n" << evaluate.str()
            << R"cpp(if(!changed) { settled=true; break; }
}
_system_clock=clock_epoch;
if(!settled) throw std::runtime_error("combinational host boundary did not settle");
)cpp";
    // Sample all host inputs from one pre-commit snapshot before ticking any host.
    out << pack.str() << "graph.evaluate_with_host([&] {\n" << unpack.str() << tick.str()
        << "});\n" << afterStep.str() << R"cpp(if(progress && (cycle+1)%progress==0) std::fprintf(stderr,"[CPPHDL graph] cycle %llu\n",(unsigned long long)(cycle+1));
if(uint32_t exit=firtool_cpphdl_runtime::exitCode()) {
std::fprintf(stderr,"Native graph simulation finished after %llu cycles (code %u)\n",(unsigned long long)(cycle+1),exit>>1);
return exit>>1; }
} } catch(const cpphdl_exception& e) { std::fprintf(stderr,"%s\n",e.text.c_str()); return 2; }
catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 2; }
std::fprintf(stderr,"Native graph simulation timed out after %llu cycles\n",(unsigned long long)limit); return 124;
}
)cpp";
    write(output / "runner.cpp", out.str());
}

void hashFile(llvm::SHA256 &hash, const fs::path &file) {
    hash.update(file.filename().string());
    hash.update(load(file)->getBuffer());
}

void lower(const fs::path &dir, const fs::path &source, const fs::path &include,
           llvm::SHA256 hash, const std::string &label) {
    auto graph = dir / "module.graph";
    auto stamp = dir / "fingerprint";
    for (const auto &path : files(dir, false))
        hashFile(hash, path);
    auto digest = llvm::toHex(hash.final(), true);
    if (fs::is_regular_file(graph) && fs::is_regular_file(stamp) && load(stamp)->getBuffer() == digest) {
        std::osyncstream(std::cout) << label << "Reusing " << dir.filename().string() << std::endl;
        return;
    }
    fs::remove(graph);
    fs::remove(stamp);
    std::osyncstream(std::cout) << label << "Lowering " << dir.filename().string() << std::endl;
    std::vector<std::string> args{compiler, "--lower-cpp-graph", dir / "partition.cc", graph,
        "cpphdl_top", "--", "-std=c++23", "-I" + dir.string(), "-I" + source.string(), "-I" + include.string()};
    std::vector<llvm::StringRef> refs(args.begin(), args.end());
    auto log = (dir / "lower.log").string();
    std::string error;
    int status = llvm::sys::ExecuteAndWait(compiler, refs, std::nullopt,
                                         {std::nullopt, log, log}, 0, 0, &error);
    if (status || !fs::is_regular_file(graph)) {
        std::ifstream input(log);
        std::regex diagnostic("error:|not found|nesting limit", std::regex::icase);
        for (std::string line; std::getline(input, line);)
            if (std::regex_search(line, diagnostic)) {
                error = line.substr(0, 500);
                break;
            }
        throw std::runtime_error(dir.filename().string() + " extraction failed (" +
                                 std::to_string(status) + "): " + log + "\n" + error);
    }
    write(stamp, digest);
    std::osyncstream(std::cout) << "  " << dir.filename().string() << ": " << fs::file_size(graph) << " bytes\n";
}
} // namespace

int main(int argc, char **argv) try {
    cl::HideUnrelatedOptions(options);
    cl::ParseCommandLineOptions(argc, argv, "Lower split firtool modules to C++HDL graph partitions\n");
    if (jobs < 1)
        throw std::runtime_error("--jobs must be positive");
    auto source = fs::canonical(sourceArg.getValue());
    auto include = fs::canonical(includeArg.getValue());
    auto output = fs::weakly_canonical(fs::absolute(outputArg.getValue()));
    compiler = fs::canonical(compiler.getValue()).string();
    const auto catalog = scan(source);
    fs::create_directories(output);
    std::set<std::string> active, reachable;
    auto visit = [&](auto &self, const std::string &name) -> void {
        if (reachable.contains(name))
            return;
        if (!catalog.contains(name))
            throw std::runtime_error("unknown module: " + name);
        if (!active.insert(name).second)
            throw std::runtime_error("cyclic hierarchy at " + name);
        for (const auto &child : catalog.at(name).children)
            self(self, child.type);
        active.erase(name);
        reachable.insert(name);
    };
    visit(visit, top);
    std::set<std::string> selected(modules.begin(), modules.end());
    if (selected.empty())
        for (const auto &name : reachable)
            if (!catalog.at(name).external)
                selected.insert(name);
    for (const auto &name : selected) {
        visit(visit, name);
        if (catalog.at(name).external)
            throw std::runtime_error("external modules require a host model: " + name);
    }
    std::vector<std::string> queue(selected.begin(), selected.end());
    llvm::SHA256 base;
    base.update(load(compiler.getValue())->getBuffer());
    for (const auto &header : files(include, true))
        hashFile(base, header);
    base.update(load(source / "cpphdl_support.h")->getBuffer());

    std::atomic<size_t> next{0};
    std::vector<std::future<void>> workers;
    for (size_t worker = 0; worker < std::min<size_t>(jobs, queue.size()); ++worker)
        workers.push_back(std::async(std::launch::async, [&] {
            try {
                for (size_t i; (i = next++) < queue.size();) {
                    auto dir = output / queue[i];
                    seed(catalog.at(queue[i]), catalog, source, dir);
                    lower(dir, source, include, base, "[" + std::to_string(i + 1) + "/" +
                          std::to_string(queue.size()) + "] ");
                }
            } catch (...) {
                next = queue.size();
                throw;
            }
        }));
    for (auto &worker : workers)
        worker.get();
    if (modules.empty()) {
        auto hosts = plan(catalog, output);
        if (top == "TestHarness")
            runner(hosts, output);
    }
} catch (const std::exception &e) {
    std::cerr << "graph partitions: " << e.what() << '\n';
    return 1;
}
