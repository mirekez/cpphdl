// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <array>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#ifdef VERILATOR
#include "VThreadedLlm.h"
#endif

long _system_clock = 0;

namespace threaded_llm {
inline void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

#ifdef VERILATOR
// One outstanding transaction per bank, independently stalled. Reset also
// cancels the controller's pending reply, as required by ClockedMemory.
struct Controller {
    bool pending = false, ready = false, valid = false;
    unsigned delay = 0, reads = 0, writes = 0;
    uint64_t data = 0;

    void drive(std::mt19937& rng) {
        ready = !pending && rng() % 4 != 0;
        if (delay) --delay;
        valid = pending && !delay;
    }
    void sample(unsigned bank, Q* image, std::mt19937& rng, bool request, bool write,
                uint32_t address, unsigned size, uint64_t payload, bool take) {
        if (valid && take) pending = false;
        if (!request || !ready) return;
        unsigned index = address / sizeof(Q);
        check(size == sizeof(Q) && address % sizeof(Q) == 0, "unaligned Q48 access");
        if (bank == 0) {
            check(!write && index < L::words, "bank 0 ownership violation");
        } else {
            check(index >= L::words && index < L::words + bank_words, "bank 1 ownership violation");
            check(write == (index >= L::words + logits), "wrong access to logit buffer");
        }
        if (write) {
            image[index] = Q(payload);
            ++writes;
        } else {
            data = uint64_t(image[index]);
            ++reads;
        }
        pending = true;
        delay = 1 + rng() % (bank ? 11 : 5);
    }
};
#endif

class Bench {
    std::array<Q, L::words> weights{};
    std::array<Q, L::words + bank_words> image{};
    std::mt19937 random{698};
    uint32_t token = 0, output = 0;
    bool valid = false, ready = false, accepted = false, returned = false;
    bool held = false, fault = false;
    int fail_bank = -1;
    unsigned pushes = 0, pops = 0, peak = 0, overlaps = 0;
#ifdef VERILATOR
    VThreadedLlm dut;
    Controller a, b;
#else
    ThreadedLlm dut;
#endif

    void tick(bool reset = false) {
#ifdef VERILATOR
        if (reset) { a = {}; b = {}; }
        a.drive(random);
        b.drive(random);
        dut.clk = 0;
        dut.reset = reset;
        dut.valid_in = valid;
        dut.token_in = token;
        dut.ready_in = ready;
        dut.bank0_out___05Fready_in = a.ready;
        dut.bank0_out___05Fvalid_in = a.valid;
        dut.bank0_out___05Fdata_in = a.data;
        dut.bank0_out___05Ferror_in = a.valid && fail_bank == 0;
        dut.bank1_out___05Fready_in = b.ready;
        dut.bank1_out___05Fvalid_in = b.valid;
        dut.bank1_out___05Fdata_in = b.data;
        dut.bank1_out___05Ferror_in = b.valid && fail_bank == 1;
        dut.eval();
        if (!reset) {
            a.sample(0, image.data(), random, dut.bank0_out___05Fvalid_out, dut.bank0_out___05Fwrite_out,
                     dut.bank0_out___05Faddr_out, dut.bank0_out___05Fsize_out,
                     dut.bank0_out___05Fdata_out, dut.bank0_out___05Fready_out);
            b.sample(1, image.data(), random, dut.bank1_out___05Fvalid_out, dut.bank1_out___05Fwrite_out,
                     dut.bank1_out___05Faddr_out, dut.bank1_out___05Fsize_out,
                     dut.bank1_out___05Fdata_out, dut.bank1_out___05Fready_out);
            overlaps += a.pending && b.pending;
        }
#define PIN(name) dut.name
#else
#define PIN(name) dut.name()
#endif
        if (!reset) {
            fault = PIN(fault_out);
            check(!fault || fail_bank >= 0, "worker fault");
            accepted = valid && PIN(ready_out);
            returned = ready && PIN(valid_out);
            if (held) check(PIN(valid_out) && output == PIN(token_out), "result changed while stalled");
            held = PIN(valid_out) && !ready;
            if (PIN(valid_out)) output = PIN(token_out);
            if (PIN(pop_out)) check(pushes > pops, "empty FIFO consumed");
            if (PIN(push_out)) check(pushes - pops < 4, "full FIFO overwritten");
            pushes += PIN(push_out);
            pops += PIN(pop_out);
            if (pushes - pops > peak) peak = pushes - pops;
        }
#undef PIN
#ifdef VERILATOR
        dut.clk = 1;
        dut.eval();
#else
        dut._work(reset);
        dut._strobe();
#endif
        ++_system_clock;
    }

    void reset() {
        valid = ready = accepted = returned = held = fault = false;
        fail_bank = -1;
        pushes = pops = peak = overlaps = 0;
        tick(true);
        tick(true);
        for (unsigned i = 0; i < C::context*C::vocab; ++i)
            image[L::words + logits + i] = INT64_MIN;
    }

public:
    Bench() {
        // Seed 698 exercises nonconstant feedback, including greedy ID zero.
        for (auto& x : weights)
            x = (Q(random() % 65536) - 32768) * (integer_llm::one / 65536);
        for (unsigned i = 0; i < C::dim; ++i) {
            weights[L::final_norm+i] = integer_llm::one;
            weights[L::layer_start+L::in+i] = integer_llm::one;
            weights[L::layer_start+L::post+i] = integer_llm::one;
        }
        const Q rotations[] = {integer_llm::one, 0, 152081576426341LL, 236853021793284LL,
            -117134918411447LL, 255938459051995LL, -278658113292530LL, 39721750808104LL};
        for (unsigned i = 0; i < C::context*C::head; ++i) weights[L::rope+i] = rotations[i];
        // Each port has a dedicated address range. Replicate the tied
        // embedding. Leave unused projection words in each bank poisoned.
        image.fill(INT64_MIN);
        for (unsigned i = 0; i < L::words; ++i) {
            if (i < L::final_norm || (i >= L::layer_start && i < L::layer_start+L::post)
                || i >= L::rope) image[i] = weights[i];
            if (i < L::layer_start || (i >= L::layer_start+L::post && i < L::rope))
                image[L::words+i] = weights[i];
        }
#ifndef VERILATOR
        cpphdl::hls::bind_external_memory(image.data(), sizeof(image));
        dut.valid_in = _ASSIGN(valid);
        dut.token_in = _ASSIGN(token);
        dut.ready_in = _ASSIGN(ready);
        dut._assign();
#endif
    }

    void cancel() {
        reset();
        valid = true;
        token = C::vocab;
        for (unsigned i = 0; i < 64; ++i) {
            tick();
            check(!accepted && !pushes, "invalid token accepted");
        }
        token = 3;
        for (unsigned i = 0; i < 100000 && pushes == 0; ++i) {
            tick();
            if (accepted) valid = false;
        }
        check(pushes == 1, "missing in-flight word before reset");
        reset();
        ready = true;
        for (unsigned i = 0; i < 32; ++i) {
            tick();
            check(!returned && !pushes && !pops, "reset leaked work");
        }
    }

#ifdef VERILATOR
    void fail(unsigned bank) {
        reset();
        fail_bank = int(bank);
        valid = ready = true;
        token = 5;
        for (unsigned i = 0; i < 100000 && !fault; ++i) {
            tick();
            if (accepted) valid = false;
            check(!returned, "failed memory request produced a token");
        }
        check(fault, "missing memory fault");
    }
#endif

    void sequence(bool feedback) {
        reset();
        integer_llm::Transformer<C> reference;
        integer_llm::NativeDot dot_product;
        Q expected[C::context][C::vocab]{};
        uint32_t answers[C::context]{};
        const uint32_t prompt[] = {1, 6, 0, 3};
        unsigned sent = 0, received = 0, stalled = 0;
        const long start = _system_clock;
        for (unsigned i = 0; i < 500000 && received < C::context; ++i) {
            if (!valid && sent < C::context && (!feedback || sent == received)) {
                token = feedback ? (sent ? output : 2) : prompt[sent];
                valid = true;
            }
            // Hold the first answer until at least one complete row queues
            // behind it. This forces observable backpressure across the link.
            ready = (feedback || received || (peak == 4 && stalled >= 12)) && random()%4 != 0;
            tick();
            if (held) ++stalled;
            if (accepted) {
                check(reference.forward(token, weights.data(), expected[sent], answers[sent], dot_product),
                      "reference rejected token");
                ++sent;
                valid = false;
            }
            if (returned) {
                check(received < sent, "unexpected output");
                for (unsigned i = 0; i < C::vocab; ++i) {
                    Q actual = image[L::words + logits + received*C::vocab+i];
                    if (actual != expected[received][i])
                        throw std::runtime_error("logit mismatch at position " + std::to_string(received) +
                            " row " + std::to_string(i) + " expected " + std::to_string(expected[received][i]) +
                            " got " + std::to_string(actual));
                }
                check(output == answers[received], "greedy ID mismatch");
                ++received;
            }
        }
        check(received == C::context, "token timeout");
        check(pushes == C::context*C::dim && pops == pushes, "activation count mismatch");
        if (!feedback) check(peak == 4 && stalled >= 12, "backpressure not exercised");
        const long elapsed = _system_clock - start;
        valid = ready = true;
        for (unsigned i = 0; i < 20; ++i) {
            tick();
            check(!accepted && !returned, "context overflow or duplicate output");
        }
#ifdef VERILATOR
        check(a.reads && b.reads && b.writes == C::context*C::vocab, "unexpected bank traffic");
        if (!feedback) check(overlaps != 0, "no concurrent memory service");
        std::printf("bank reads %u/%u, logit writes %u, simultaneous pending cycles %u\n",
                    a.reads, b.reads, b.writes, overlaps);
#endif
        std::printf("%s IDs", feedback ? "feedback" : "prompt");
        for (auto id : answers) std::printf(" %u", id);
        std::printf(", %u FIFO words, peak %u, %ld clocks\n", pops, peak, elapsed);
    }
};
}

int main() {
    try {
        threaded_llm::Bench bench;
#ifdef VERILATOR
        bench.fail(0);
        bench.fail(1);
#endif
        bench.cancel();
        bench.sequence(false);
        bench.sequence(true);
        std::puts("PASS 8 tokens and 64 bit-exact Q16.48 logits");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
}
