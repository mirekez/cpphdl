#include "Parent.cpp"
#include "Leaf.cpp"
#include "model.h"
#include <cstdio>
long _system_clock = 0;
int main() {
    Parent reference;
    reference.initialize();
    cpphdl_native::Model graph;
    cpphdl::logic<8> data = 0;
    cpphdl::logic<2> enable = 3;
    cpphdl::logic<1> reset = 1;
    reference.data = _ASSIGN(data);
    reference.enable = _ASSIGN(enable);
    reference.reset = _ASSIGN(reset);
    reference._assign();
    for (unsigned cycle = 0; cycle < 2048; ++cycle) {
        data = cycle * 37;
        enable = cycle ? ((cycle * 13) >> 3) & 3 : 3;
        reset = cycle % 17 == 0;
        graph.r_data[0] = uint64_t(data);
        graph.r_enable[0] = uint64_t(enable);
        graph.r_reset[0] = uint64_t(reset);
        ++_system_clock;
        reference._work(false);
        reference._strobe();
        ++_system_clock;
        graph.step();
        if (graph.r_result[0] != uint64_t(reference.result())) {
            std::printf("cycle %u: graph=%u cpp=%llu\n", cycle, graph.r_result[0],
                        (unsigned long long)uint64_t(reference.result()));
            return 1;
        }
    }
    std::puts("partitioned graph: enables, reset arguments, ROMs and independent RAMs PASS (2048 cycles)");
}
