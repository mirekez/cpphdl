#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include <fesvr/dtm.h>
#include <fesvr/elfloader.h>

#include "model_api.h"

long _system_clock = 0;

namespace {

class PreloadAwareDtm : public dtm_t {
public:
    PreloadAwareDtm(int argc, char** argv) : dtm_t(argc, argv) {}
    bool is_address_preloaded(addr_t, size_t) override { return true; }
    void reset() override {}
};

dtm_t* debugTransport = nullptr;

} // namespace

extern "C" int debug_tick(unsigned char* req_valid, unsigned char req_ready,
                          int* req_addr, int* req_op, int* req_data,
                          unsigned char resp_valid, unsigned char* resp_ready,
                          int resp_status, int resp_data)
{
    dtm_t::resp response{
        .resp = static_cast<uint32_t>(resp_status),
        .data = static_cast<uint32_t>(resp_data),
    };
    debugTransport->tick(req_ready, resp_valid, response);
    *resp_ready = debugTransport->resp_ready();
    *req_valid = debugTransport->req_valid();
    *req_addr = debugTransport->req_bits().addr;
    *req_op = debugTransport->req_bits().op;
    *req_data = debugTransport->req_bits().data;
    return debugTransport->done() ? (debugTransport->exit_code() << 1 | 1) : 0;
}

extern "C" int jtag_tick(unsigned char* tck, unsigned char* tms,
                         unsigned char* tdi, unsigned char* trstn, unsigned char)
{
    *tck = 0;
    *tms = 0;
    *tdi = 0;
    *trstn = 1;
    return 0;
}

namespace {

// FESVR supplies PT_LOAD contents, zero-filled BSS and the tohost symbol.
class SramPreload final : public memif_t {
public:
    SramPreload() : memif_t(nullptr) {}
    endianness_t get_target_endianness() const override { return endianness_little; }

    void write(addr_t address, size_t size, const void* data) override {
        constexpr addr_t dramBase = 0x80000000;
        constexpr addr_t preloadSize = 0x00ffffff;
        if (address < dramBase || address >= dramBase + preloadSize ||
            size > dramBase + preloadSize - address)
            throw std::out_of_range("ELF segment outside CVA6 preload window");
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i)
            cpphdl_model_write_byte(address - dramBase + i, bytes[i]);
    }
};

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s program.riscv [max_cycles]\n", argv[0]);
        return 2;
    }
    const uint64_t maxCycles = argc > 2 ? std::strtoull(argv[2], nullptr, 0) : 500000;
    char* dtmArgv[] = {argv[0], argv[1]};
    debugTransport = new PreloadAwareDtm(2, dtmArgv);
    cpphdl_model_create();
    constexpr uint64_t resetCycles = 10;
    cpphdl_model_set_reset(false);
    cpphdl_model_set_rtc(false);
    for (uint64_t cycle = 0; cycle < resetCycles; ++cycle) {
        cpphdl_model_work(true);
        cpphdl_model_strobe();
        ++_system_clock;
    }
    cpphdl_model_set_reset(true);
    try {
        SramPreload memory;
        reg_t entry = 0;
        auto symbols = load_elf(argv[1], &memory, &entry, 32);
        const uint32_t tohost = symbols["tohost"];
        if (!tohost) throw std::runtime_error("ELF has no nonzero tohost symbol");
        cpphdl_model_apply_memory();
        cpphdl_model_configure(maxCycles, tohost);
        std::fprintf(stderr, "cpphdl testharness loaded entry=0x%08x tohost=0x%08x\n",
                     static_cast<uint32_t>(entry), tohost);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", argv[1], error.what());
        return 2;
    }

    bool rtc = false;
    uint64_t mainTime = resetCycles;
    const auto simulationStart = std::chrono::steady_clock::now();
    uint64_t simulatedCycles = 0;
    const auto reportSimulation = [&] {
        if (std::getenv("CVA6_BENCH_STATS") != nullptr) {
            const double seconds = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - simulationStart).count();
            std::fprintf(stderr, "CVA6_BENCH reset_cycles=%llu work_cycles=%llu total_cycles=%llu work_seconds=%.9f\n",
                         static_cast<unsigned long long>(resetCycles),
                         static_cast<unsigned long long>(simulatedCycles),
                         static_cast<unsigned long long>(resetCycles + simulatedCycles), seconds);
        }
    };
    cpphdl_model_work(false);

    uint64_t committedInstructions = 0;
    uint32_t lastCommittedPc = 0;
    uint32_t lastCommittedInsn = 0;
    const bool traceCommits = std::getenv("CPPHDL_TRACE_COMMITS") != nullptr;
    const bool observeCommits = traceCommits ||
        std::getenv("CPPHDL_OBSERVE_COMMITS") != nullptr;
    for (; mainTime < maxCycles; ++mainTime) {
        cpphdl_model_strobe();
        ++simulatedCycles;
        if (observeCommits) {
            const std::size_t commitLanes = cpphdl_model_commit_lanes();
            for (std::size_t lane = 0; lane < commitLanes; ++lane) {
                const CpphdlCommit committed = cpphdl_model_commit(lane);
                if (committed.valid) {
                    ++committedInstructions;
                    lastCommittedPc = committed.pc;
                    lastCommittedInsn = committed.insn;
                    if (traceCommits) {
                        std::fprintf(stderr,
                                     "CPPCOMMIT cycle=%llu ordinal=%llu lane=%zu order=%llu pc=0x%08x "
                                     "next=0x%08x insn=0x%08x trap=%u cause=0x%08x "
                                     "rd=x%u data=0x%08x\n",
                                     static_cast<unsigned long long>(mainTime),
                                     static_cast<unsigned long long>(committedInstructions), lane,
                                     static_cast<unsigned long long>(committed.order),
                                     lastCommittedPc,
                                     committed.nextPc,
                                     lastCommittedInsn,
                                     static_cast<unsigned>(committed.trap),
                                     committed.cause,
                                     static_cast<unsigned>(committed.rd),
                                     committed.data);
                    }
                }
            }
        }
        if ((mainTime % 10000) == 0) {
            std::fprintf(stderr,
                         "cpphdl progress cycle=%llu commits=%llu pc=0x%08x insn=0x%08x\n",
                         static_cast<unsigned long long>(mainTime),
                         static_cast<unsigned long long>(committedInstructions),
                         lastCommittedPc, lastCommittedInsn);
        }

        ++_system_clock;
        cpphdl_model_work(false);
        const uint32_t exit = cpphdl_model_exit();
        if (exit & 1u) {
            const uint32_t code = exit >> 1;
            reportSimulation();
            // mainTime labels the edge just executed; it is not the edge count.
            const uint64_t completedCycles = resetCycles + simulatedCycles;
            if (code == 0) {
                std::fprintf(stderr, "%s *** SUCCESS *** (tohost = 0) after %llu cycles\n",
                             argv[1], static_cast<unsigned long long>(completedCycles));
                return 0;
            }
            std::fprintf(stderr, "%s *** FAILED *** (tohost = %u) after %llu cycles\n",
                         argv[1], code, static_cast<unsigned long long>(completedCycles));
            return static_cast<int>(code);
        }

        if ((mainTime % 2) == 0) {
            rtc = !rtc;
            cpphdl_model_set_rtc(rtc);
        }
    }

    reportSimulation();

    std::fprintf(stderr,
                 "%s *** FAILED *** (timeout after %llu cycles, commits=%llu, "
                 "pc=0x%08x, insn=0x%08x)\n",
                 argv[1], static_cast<unsigned long long>(mainTime),
                 static_cast<unsigned long long>(committedInstructions),
                 lastCommittedPc, lastCommittedInsn);
    return 1;
}
