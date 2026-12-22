#include "../Thread.h"

#ifndef FIFO_DEPTH
#define FIFO_DEPTH 2
#endif

class ThreadFifoTop : public cpphdl::Module {
    cpphdl::hls::ThreadFifo<13, FIFO_DEPTH> fifo;
public:
    _PORT(bool) valid_in, ready_out, ready_in, valid_out;
    _PORT(uint16_t) data_in, data_out;

    void _assign() {
        fifo.write_valid_in = _ASSIGN(valid_in());
        fifo.write_data_in = _ASSIGN(cpphdl::u<13>(data_in()));
        fifo.read_ready_in = _ASSIGN(ready_in());
        fifo._assign();
        ready_out = _ASSIGN(fifo.write_ready_out());
        valid_out = _ASSIGN(fifo.read_valid_out());
        data_out = _ASSIGN(uint16_t(fifo.read_data_out()));
    }
    void _work(bool reset) { fifo._work(reset); }
    void _strobe() { fifo._strobe(); }
};

#ifndef SYNTHESIS
#include <cstdio>
#include <deque>
#include <random>
#include <stdexcept>
#ifdef VERILATOR
#include "VThreadFifoTop.h"
#endif
long _system_clock = 0;

int main() {
    std::deque<uint16_t> expected;
    std::mt19937 rng(47);
    unsigned pushes = 0, pops = 0, simultaneous = 0;
    bool valid = false, ready = false;
    uint16_t data = 0;
#ifdef VERILATOR
    VThreadFifoTop dut;
#else
    ThreadFifoTop dut;
    dut.valid_in = _ASSIGN(valid);
    dut.ready_in = _ASSIGN(ready);
    dut.data_in = _ASSIGN(data);
    dut._assign();
#endif
    auto tick = [&](bool reset, bool offer, bool consume) {
        // A stalled producer holds both valid and its packet until admission.
        if (!valid && offer) {
            valid = true;
            data = uint16_t(rng());
        }
        ready = consume;
#ifdef VERILATOR
        dut.clk = 0; dut.reset = reset;
        dut.valid_in = valid; dut.ready_in = ready; dut.data_in = data;
        dut.eval();
        const bool canPush = dut.ready_out, canPop = dut.valid_out;
        const uint16_t front = dut.data_out;
#else
        const bool canPush = !reset && dut.ready_out(), canPop = !reset && dut.valid_out();
        const uint16_t front = canPop ? dut.data_out() : 0;
#endif
        if (reset) expected.clear();
        else {
            // Admission uses pre-edge occupancy even on a simultaneous request.
            if (canPush != (expected.size() < FIFO_DEPTH) || canPop != !expected.empty())
                throw std::runtime_error("FIFO ready/valid disagrees with occupancy");
            if (canPop && front != expected.front())
                throw std::runtime_error("FIFO data reordered or changed while stalled");
            if (canPop && ready) { expected.pop_front(); ++pops; }
            if (canPush && valid) { expected.push_back(data & 0x1fff); ++pushes; }
            simultaneous += canPop && ready && canPush && valid;
        }
#ifdef VERILATOR
        dut.clk = 1; dut.eval();
#else
        dut._work(reset); dut._strobe();
#endif
        if (reset || canPush) valid = false;
        ++_system_clock;
    };
    tick(true, false, false);
    tick(false, true, true);                       // No empty bypass.
    for (unsigned i = 1; i < FIFO_DEPTH; ++i) tick(false, true, false);
    for (unsigned i = 0; i < 16; ++i) tick(false, true, false);
    tick(false, true, true);                       // Full FIFO admits only the pop.
    for (unsigned i = 0; i < 64; ++i) tick(false, true, true);
    tick(true, true, true);                        // Cancel a nonempty queue.
    for (unsigned i = 0; i < 4096; ++i) {
        const bool offer = rng() % 3 != 0;
        tick(false, offer, rng() % 2 != 0);
    }
    for (unsigned i = 0; i < FIFO_DEPTH + 2; ++i) tick(false, false, true);
    if (!expected.empty() || valid || simultaneous < 64)
        throw std::runtime_error("FIFO did not drain or exercise concurrent transfers");
    std::printf("PASS ThreadFifo depth %u, %u pushes, %u pops, %u simultaneous transfers\n",
                unsigned(FIFO_DEPTH), pushes, pops, simultaneous);
}
#endif
