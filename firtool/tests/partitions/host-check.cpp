#include "HostTop.cpp"
#include "host-model.h"
#include <cstdio>
long _system_clock = 0;
int main() {
    HostTop reference;
    Host host;
    cpphdl_native::Model graph;
    cpphdl::logic<8> data = 0, hostData = 0;
    cpphdl::logic<1> enable = 0, reset = 0;
    reference.data = _ASSIGN(data);
    reference.enable = _ASSIGN(enable);
    reference.reset = _ASSIGN(reset);
    reference._assign();
    host.data = _ASSIGN(hostData);
    host._assign();
    for (unsigned cycle = 0; cycle < 2048; ++cycle) {
        data = cycle * 37;
        enable = (cycle >> 2) & 1;
        reset = cycle % 19 == 0;
        ++_system_clock;
        graph.r_data[0] = uint64_t(data);
        graph.r_enable[0] = uint64_t(enable);
        graph.r_reset[0] = uint64_t(reset);
        graph.h0_result[0] = uint64_t(host.result());
        bool callbackFailed = false;
        try {
            graph.evaluate_with_host([&] {
                if (graph.r_result[0] != uint64_t(reference.result()) ||
                    graph.host_control_0_enable[0] != uint64_t(enable) ||
                    graph.h0_enable[0] != uint64_t(enable))
                    throw std::runtime_error("host snapshot mismatch");
                hostData = graph.h0_data[0];
                if (graph.host_control_0_enable[0])
                    host._work(graph.host_control_0_work_reset[0]);
                host._strobe();
                if (cycle % 41 == 0)
                    throw std::runtime_error("expected host failure");
            });
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()) != "expected host failure")
                throw;
            callbackFailed = true;
        }
        if (callbackFailed != (cycle % 41 == 0))
            throw std::runtime_error("host failure was not propagated");
        reference._work(false);
        reference._strobe();
    }
    std::puts(
        "partitioned graph: host snapshots, conditional callbacks and exception recovery PASS (2048 cycles)");
}
