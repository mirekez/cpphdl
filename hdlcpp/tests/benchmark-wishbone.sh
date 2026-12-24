#!/usr/bin/env bash
# Shared RV32I program and byte-addressed Wishbone testbench.
block_simulation=1
fixture_inputs+=("$script_dir/../benchmark-wishbone.sh")

prepare_wishbone() {
    local size=$1 repeats=$2 checksum=$3
    local -a rv32_workload_flags=(-DMATRIX_SIZE="$size" -DMATRIX_REPEATS="$repeats")
    printf '#define EXPECTED_RESULT "CVA6_MMUL size=%d repeats=%d macs=%d checksum=%s\\nPASSED\\n"\n' \
        "$size" "$repeats" "$((size*size*size*repeats))" "$checksum" > workload.h
    printf '#define EXPECTED_CHECKSUM "%s"\n' "$checksum" >> workload.h
    # RV32I needs software arithmetic helpers. Link them into the bare-metal
    # image so the compiler does not need an RV32I libgcc multilib installation.
    cat > arithmetic.c <<'EOF'
#include <stdint.h>

uint32_t __mulsi3(uint32_t a, uint32_t b) {
    uint32_t product = 0;
    while (b != 0) {
        if (b & 1) product += a;
        a <<= 1;
        b >>= 1;
    }
    return product;
}

static uint32_t divide(uint32_t a, uint32_t b, uint32_t *remainder) {
    uint32_t quotient = 0;
    if (b == 0) {
        *remainder = a;
        return UINT32_MAX;
    }
    for (unsigned bit = 32; bit != 0; --bit) {
        const unsigned shift = bit - 1;
        if ((a >> shift) >= b) {
            a -= b << shift;
            quotient |= UINT32_C(1) << shift;
        }
    }
    *remainder = a;
    return quotient;
}

uint32_t __udivsi3(uint32_t a, uint32_t b) {
    uint32_t remainder;
    return divide(a, b, &remainder);
}

uint32_t __umodsi3(uint32_t a, uint32_t b) {
    uint32_t remainder;
    divide(a, b, &remainder);
    return remainder;
}
EOF
    stage workload rv32_program 0x00000000 0x10000000 rv32i arithmetic.c
    run_args=("$run/workload.bin")
    cat > runner.cpp <<'EOF'
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include "workload.h"
#include "simulator.h"
#include "benchmark-blocks.h"

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    constexpr uint32_t mailbox = 0x10000000;
    BenchCpu host;
    auto& ram = host.ram.data;
    std::ifstream image(argv[1], std::ios::binary);
    image.read(reinterpret_cast<char*>(ram.data()), ram.size());
    if (!image.eof() || image.bad() || image.gcount() == 0) return 2;
#ifndef NATIVE
    Verilated::threadContextp()->threads(BENCH_SIM_THREADS);
#endif
    Dut dut;
    PORT(reset) = 1;
    PORT(instr_ack) = 0;
    PORT(data_ack) = 0;
    PORT(instr_data) = 0;
    PORT(read_data) = 0;
    settle(dut);
    for (unsigned i = 0; i < 8; ++i) tick(dut);
    PORT(reset) = 0;
    settle(dut);

    auto cycle = [](Dut& dut, BenchCpu& host, unsigned cycles) {
        const bool fetch = PORT(instr_req);
        const bool access = PORT(data_req);
        const bool write = access && PORT(write_enable);
        const uint32_t instr_address = PORT(instr_addr);
        const uint32_t data_address = PORT(data_addr);
        const uint32_t write_value = PORT(write_data);
        const unsigned select = PORT(byte_select);
        const uint32_t instr = fetch ? host.load(instr_address) : 0;
        const uint32_t data = access && !write ? host.load(data_address) : 0;

        PORT(instr_ack) = fetch;
        PORT(instr_data) = instr;
        PORT(data_ack) = access;
        PORT(read_data) = data;
        settle(dut);
        tick(dut);

        if (fetch) {
            ++host.fetches;
            host.hash(cycles); host.hash(0); host.hash(instr_address); host.hash(instr);
        }
        if (!access) return false;
        if (!write) {
            ++host.reads;
            host.hash(cycles); host.hash(1); host.hash(data_address); host.hash(select); host.hash(data);
            return false;
        }
        ++host.writes;
        host.hash(cycles); host.hash(2); host.hash(data_address); host.hash(select);
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (select & (1u << lane)) host.hash(uint8_t(write_value >> (8 * lane)));
        }
        if (data_address == mailbox) {
            if (select == 1) {
                host.console.push_back(char(write_value));
                return false;
            }
            host.passed = select == 15 && write_value == 256;
            return true;
        }
        host.store(data_address, select, write_value);
        return false;
    };
    auto marker = [](Dut& dut) -> std::optional<uint32_t> {
        if (PORT(instr_req)) return PORT(instr_addr);
        return {};
    };
    const auto started = std::chrono::steady_clock::now();
    const unsigned cycles = runCycles(dut, host, 1500000000, cycle, marker);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
    if (!cycles) { fprintf(stderr, "simulation timed out\n"); return 1; }
    fputs(host.console.c_str(), stdout);
    if (!host.passed || host.console != EXPECTED_RESULT)
        return 1;
    printf("BENCH_RESULT cycles=%u fetches=%" PRIu64 " reads=%" PRIu64 " writes=%" PRIu64
           " wishbone_trace=%016" PRIx64 " checksum=" EXPECTED_CHECKSUM "\n",
           cycles, host.fetches, host.reads, host.writes, host.digest);
    printf("BENCH_SECONDS %.9f\nBENCH_PASS\n", seconds);
    return 0;
}
EOF
}
