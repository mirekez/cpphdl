#include <cpphdl_graph_temporal.h>
#include <optional>
#include <stdexcept>

struct Counter {
    uint32_t value = 0;
    template<class Visitor> void __cpphdl_visit_state(Visitor visit) { visit(value, 32); }
    void __cpphdl_invalidate_state() {}
    void __cpphdl_invalidate_memories() {}
};

struct Host {
    unsigned ram = 0, initial = 0;
    std::vector<unsigned> trace;
    void start(const Host& source) { initial = ram = source.ram; }
    bool valid(const Host& source) const { return initial == source.ram; }
    void publish(Host& destination) const {
        destination.ram = ram;
        destination.trace.insert(destination.trace.end(), trace.begin(), trace.end());
    }
};

int main() {
    using namespace cpphdl::graph_runtime;
    // The first four-block batch starts after cycle 4097. Perturb either
    // state or RAM in its first block, then trap on stale data in the second.
    for (unsigned mode : {0, 1, 2}) {
        auto cycle = [mode](Counter& dut, Host& host, unsigned time) {
            ++dut.value;
            if (time == 4500) {
                if (mode == 1) ++dut.value;
                if (mode == 2) ++host.ram;
            }
            if (time == 5200 && ((mode == 1 && dut.value == time) || (mode == 2 && !host.ram)))
                throw std::runtime_error("stale speculative execution");
            host.trace.push_back(dut.value + host.ram);
            return time == 15123;
        };
        auto marker = [](const Counter& dut) { return std::optional<unsigned>(dut.value % 1024); };
        Counter serial, parallel;
        Host expected, actual;
        unsigned time = 0;
        while (!cycle(serial, expected, ++time)) {}
        TemporalStats stats;
        const auto end = runTemporal(parallel, actual, 20000, 4, cycle, marker, stats);
        if (end != time || expected.trace != actual.trace || serial.value != parallel.value ||
            expected.ram != actual.ram || !stats.accepted || !stats.parallelCycles) return 1;
        if (mode && stats.attempts == stats.accepted) return 1;
    }
}
