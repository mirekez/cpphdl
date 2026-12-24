#include <cpphdl_graph_temporal.h>
#include <optional>
#include <stdexcept>

struct Counter {
    uint32_t value = 0;
    template<class Visitor> void __cpphdl_visit_state(Visitor visit) { visit(value, 32); }
    void __cpphdl_invalidate_state() {}
    void __cpphdl_invalidate_memories() {}
};

struct SplitCounter : Counter {
    uint32_t high = 0;
    uint8_t low = 0;
    template<class Visitor> void __cpphdl_visit_state(Visitor visit) {
        visit(value, 32);
        visit(high, 32);
        visit(low, 8);
    }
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

    // A carry advances the upper register by a non-unit amount. Neither a
    // constant nor an alternating stride can extrapolate this sequence.
    auto count = [](SplitCounter& dut, Host& host, unsigned time) {
        ++dut.value;
        if (time % 1024 == 1) {
            dut.low += 113;
            if (dut.low < 113) dut.high += 7;
        }
        host.trace.push_back(dut.high * 256 + dut.low);
        return time == 64000;
    };
    auto mark = [](const Counter& dut) { return std::optional<unsigned>(dut.value % 1024); };
    SplitCounter reference, split;
    Host expected, actual;
    for (unsigned t = 1; t <= 64000; ++t) count(reference, expected, t);
    TemporalStats stats;
    if (runTemporal(split, actual, 70000, 4, count, mark, stats) != 64000 ||
        actual.trace != expected.trace || stats.parallelCycles < 32000) return 1;

    // After a RAM dependency ends a productive phase, the same marker
    // recurs. A fresh pair of strides should suffice to re-enter parallel
    // execution before the short second phase ends.
    Counter recurring;
    Host host;
    TemporalStats phases;
    auto phase = [](Counter& dut, Host& host, unsigned time) {
        ++dut.value;
        if (time == 6000) ++host.ram;
        host.trace.push_back(host.ram);
        return time == 10800;
    };
    if (runTemporal(recurring, host, 15000, 4, phase, mark, phases) != 10800 ||
        host.trace.size() != 10800 || host.trace[5998] != 0 || host.trace[5999] != 1 ||
        phases.parallelCycles <= 1024) return 1;
}
