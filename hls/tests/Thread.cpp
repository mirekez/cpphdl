#include "../Thread.h"

struct RunningSum {
    uint32_t total = 7;
    uint64_t command(uint32_t tag, uint32_t value, uint32_t) {
        total += value;
        return (uint64_t(tag) << 32) | total;
    }
};

// Two instances of the same specialization must own independent state.
// A blocked left response must never stall the right worker.
class ThreadTop : public cpphdl::Module {
#ifdef THREAD_PIPELINE
    using Worker = cpphdl::hls::ClockedPipeline<RunningSum, 1>;
#else
    using Worker = cpphdl::hls::ClockedDelayer<RunningSum>;
#endif
    cpphdl::hls::Thread<Worker> left, right;
public:
    _PORT(bool) left_valid_in, left_ready_out, left_ready_in, left_valid_out;
    _PORT(bool) right_valid_in, right_ready_out, right_ready_in, right_valid_out;
    _PORT(uint32_t) left_in, right_in;
    _PORT(uint64_t) left_out, right_out;
    _PORT(bool) fault_out;

    void _assign() {
        left.command_valid_in = _ASSIGN(left_valid_in());
        left.operation_in = _ASSIGN(1u);
        left.index_in = _ASSIGN(left_in());
        left.value_in = _ASSIGN(0u);
        left.response_ready_in = _ASSIGN(left_ready_in());
        left._assign();
        left_ready_out = _ASSIGN(left.command_ready_out());
        left_valid_out = _ASSIGN(left.response_valid_out());
        left_out = _ASSIGN(left.result_out());

        right.command_valid_in = _ASSIGN(right_valid_in());
        right.operation_in = _ASSIGN(2u);
        right.index_in = _ASSIGN(right_in());
        right.value_in = _ASSIGN(0u);
        right.response_ready_in = _ASSIGN(right_ready_in());
        right._assign();
        right_ready_out = _ASSIGN(right.command_ready_out());
        right_valid_out = _ASSIGN(right.response_valid_out());
        right_out = _ASSIGN(right.result_out());
        fault_out = _ASSIGN(left.fault_out() != 0 || right.fault_out() != 0);
    }
    void _work(bool reset) { left._work(reset); right._work(reset); }
    void _strobe() { left._strobe(); right._strobe(); }
};

#ifndef SYNTHESIS
#include <cstdio>
#include <stdexcept>
#ifdef VERILATOR
#include "VThreadTop.h"
#endif
long _system_clock = 0;

struct Lane {
    uint32_t tag, value, sum = 7;
    bool pending = false, ready = false, valid = true, stalled = false;
    unsigned completed = 0;

    void check(bool reset, bool accepted, bool response, uint64_t data) {
        if (reset) { sum = 7; pending = stalled = false; return; }
        if (stalled && !response) throw std::runtime_error("stalled response disappeared");
        stalled = response && !ready;
        if (response) {
            if (!pending || data != ((uint64_t(tag) << 32) | sum))
                throw std::runtime_error("wrong thread state or unstable response");
            if (ready) { pending = false; ++completed; }
        }
        if (valid && accepted) {
            if (pending) throw std::runtime_error("thread overwrote an unanswered command");
            sum += value;
            value += tag * 0xf1357a93u;
            pending = true;
        }
    }
};

int main() {
    Lane a{1, 13}, b{2, 29};
#ifdef VERILATOR
    VThreadTop dut;
#else
    ThreadTop dut;
    dut.left_valid_in = _ASSIGN(a.valid);
    dut.right_valid_in = _ASSIGN(b.valid);
    dut.left_ready_in = _ASSIGN(a.ready);
    dut.right_ready_in = _ASSIGN(b.ready);
    dut.left_in = _ASSIGN(a.value);
    dut.right_in = _ASSIGN(b.value);
    dut._assign();
#endif
    unsigned independent = 0;
    for (unsigned cycle = 0; cycle < 2200; ++cycle) {
        const bool reset = cycle == 0 || cycle == 100;
        a.ready = cycle > 100 && cycle % 5 != 0;
        b.ready = cycle % 3 != 0;
#ifdef VERILATOR
        dut.clk = 0; dut.reset = reset;
        dut.left_valid_in = a.valid; dut.right_valid_in = b.valid;
        dut.left_ready_in = a.ready; dut.right_ready_in = b.ready;
        dut.left_in = a.value; dut.right_in = b.value;
        dut.eval();
#define PIN(name) dut.name
#else
#define PIN(name) dut.name()
#endif
        if (!reset && PIN(fault_out)) throw std::runtime_error("thread fault");
        if (!reset && PIN(left_valid_out) && !a.ready && PIN(right_valid_out) && b.ready)
            ++independent;
        const bool takeA = !reset && PIN(left_ready_out), takeB = !reset && PIN(right_ready_out);
        const bool outA = !reset && PIN(left_valid_out), outB = !reset && PIN(right_valid_out);
        const uint64_t resultA = outA ? PIN(left_out) : 0, resultB = outB ? PIN(right_out) : 0;
#undef PIN
#ifdef VERILATOR
        dut.clk = 1; dut.eval();
#else
        dut._work(reset); dut._strobe();
#endif
        a.check(reset, takeA, outA, resultA);
        b.check(reset, takeB, outB, resultB);
        // Finish the last offer independently on each input before draining.
        if (cycle >= 2100 && takeA) a.valid = false;
        if (cycle >= 2100 && takeB) b.valid = false;
        ++_system_clock;
    }
    if (a.valid || b.valid || a.pending || b.pending || a.completed < 100 || b.completed < 100 || independent < 5)
        throw std::runtime_error("thread did not progress independently or drain");
    std::printf("PASS Thread responses %u/%u, %u while peer stalled\n",
                a.completed, b.completed, independent);
}
#endif
