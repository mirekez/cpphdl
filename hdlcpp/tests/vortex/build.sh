#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"

project=vortex
block_simulation=1
url=https://github.com/vortexgpgpu/vortex.git
revision=d425a56ef6299971cce5de629d6fe626b98cafa9
description='Vortex 2.3 RV32 GPU, four SIMT lanes running five 32x32 integer matrix multiplies.'

gpu_program() {
    local gcc cross
    gcc=$(find_tool "${CROSS_COMPILE:+${CROSS_COMPILE}gcc}" riscv64-unknown-elf-gcc \
        riscv32-unknown-elf-gcc "$HOME/riscv/bin/riscv64-unknown-elf-gcc")
    cross=${gcc%gcc}
    cat > workload.h <<'EOF'
#define RAM_BASE 0x80000000u
enum {
    MATRIX_SIZE = 32,
    MATRIX_REPEATS = 5,
    MATRIX_BYTES = MATRIX_SIZE * MATRIX_SIZE * sizeof(int),
    MATRIX_A = 0x2000,
    MATRIX_B = MATRIX_A + MATRIX_REPEATS * MATRIX_BYTES,
    MATRIX_C = MATRIX_B + MATRIX_BYTES
};
EOF
    cat > start.S <<'EOF'
.section .text.start, "ax"
.global _start
_start:
    li t0, 15
    .insn r 0x0b, 0, 0, x0, t0, x0
    csrr a0, 0xcc0
    li sp, 0x80020000
    slli t0, a0, 12
    sub sp, sp, t0
    call multiply
    .insn r 0x0b, 0, 0, x0, x0, x0
1:  j 1b
EOF
    cat > kernel.c <<'EOF'
#include "workload.h"

void multiply(unsigned lane) {
    typedef int Matrix[MATRIX_SIZE][MATRIX_SIZE];
    const volatile Matrix *a = (const volatile Matrix *)(RAM_BASE + MATRIX_A);
    const volatile Matrix *b = (const volatile Matrix *)(RAM_BASE + MATRIX_B);
    volatile Matrix *c = (volatile Matrix *)(RAM_BASE + MATRIX_C);
    for (unsigned repeat = 0; repeat < MATRIX_REPEATS; ++repeat) {
        for (unsigned row = lane; row < MATRIX_SIZE; row += 4) {
            for (unsigned col = 0; col < MATRIX_SIZE; ++col) {
                int sum = 0;
                for (unsigned k = 0; k < MATRIX_SIZE; ++k) sum += a[repeat][row][k] * (*b)[k][col];
                c[repeat][row][col] = sum;
            }
        }
    }
}
EOF
    cat > workload.ld <<'EOF'
ENTRY(_start)
SECTIONS { . = 0x80000000; .text : { *(.text.start) *(.text*) } }
EOF
    "${cross}gcc" -march=rv32im_zicsr -mabi=ilp32 -O2 -ffreestanding -nostdlib -static -no-pie \
        -Wl,--no-relax,--build-id=none -T workload.ld start.S kernel.c -o workload.elf || return
    "${cross}objcopy" -O binary workload.elf workload.bin
}

prepare_fixture() {
    local rtl=$source/hw/rtl
    {
        printf '%s\n' '+define+SYNTHESIS' '+define+EXT_F_DISABLE' '+define+NUM_CORES=1' '+define+NUM_WARPS=2' \
            '+define+NUM_THREADS=4' '+define+MEM_BLOCK_SIZE=16' '+define+PLATFORM_MEMORY_NUM_BANKS=1' \
            '+define+ICACHE_SIZE=256' '+define+DCACHE_SIZE=256' '+define+ICACHE_NUM_WAYS=2' \
            '+define+DCACHE_NUM_WAYS=2' '+define+LMEM_DISABLE' '+libext+.sv+.v'
        for dir in "$rtl" "$rtl/"{libs,interfaces,core,mem,cache,fpu}; do
            printf '%s\n' "+incdir+$dir" "-y $dir"
        done
        printf '%s\n' "$rtl/VX_gpu_pkg.sv" "$rtl/fpu/VX_fpu_pkg.sv" "$rtl/Vortex.sv" "$run/benchmark.sv"
    } > sources.f
    cat > benchmark.sv <<'EOF'
module benchmark import VX_gpu_pkg::*; (
    input clk, run_reset,
    output req_valid, req_write, output [15:0] req_mask,
    output [VX_MEM_ADDR_WIDTH-1:0] req_address,
    output [127:0] req_data, output [VX_MEM_TAG_WIDTH-1:0] req_tag,
    input rsp_valid, input [127:0] rsp_data, input [VX_MEM_TAG_WIDTH-1:0] rsp_tag,
    output rsp_ready, busy,
    input dcr_valid, input [11:0] dcr_address, input [31:0] dcr_data
);
    Vortex dut (
        .clk(clk), .reset(run_reset), .busy(busy),
        .mem_req_valid('{req_valid}), .mem_req_rw('{req_write}), .mem_req_byteen('{req_mask}),
        .mem_req_addr('{req_address}), .mem_req_data('{req_data}), .mem_req_tag('{req_tag}), .mem_req_ready('{1'b1}),
        .mem_rsp_valid('{rsp_valid}), .mem_rsp_data('{rsp_data}), .mem_rsp_tag('{rsp_tag}), .mem_rsp_ready('{rsp_ready}),
        .dcr_wr_valid(dcr_valid), .dcr_wr_addr(dcr_address), .dcr_wr_data(dcr_data)
    );
endmodule
EOF
    cat > runner.cpp <<'EOF'
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include "simulator.h"
#include "workload.h"
#include "benchmark-blocks.h"

using Line = std::array<uint32_t, 4>;
struct Response {
    uint32_t tag;
    Line data;
#ifdef BENCH_BLOCK_THREADS
    bool operator==(const Response&) const = default;
#endif
};

struct Gpu {
    BenchRam<Line, 0x20000 / 16> ram;
    bool ran = false;
    std::deque<Response> responses;
    uint64_t reads = 0, writes = 0;
#ifdef BENCH_BLOCK_THREADS
    std::deque<Response> initial;
    bool started = false;
    void start(const Gpu& source) {
        ram.start(source.ram);
        initial = responses = source.responses;
        started = ran = source.ran;
    }
    bool valid(const Gpu& source) const {
        return started == source.ran && initial == source.responses && ram.valid(source.ram);
    }
    void publish(Gpu& target) const {
        ram.publish(target.ram);
        target.ran = ran;
        target.responses = responses;
        target.reads += reads;
        target.writes += writes;
    }
#endif
};

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    Gpu host;
    auto& ram = host.ram.data;
    std::ifstream program(argv[1], std::ios::binary);
    program.read(reinterpret_cast<char*>(ram.data()), MATRIX_A);
    if (!program.eof() || program.bad() || program.gcount() == 0) return 2;
    auto word = [&](uint32_t offset) -> uint32_t& { return ram.at(offset / 16).at((offset / 4) % 4); };
    for (unsigned row = 0; row < MATRIX_SIZE; ++row) {
        for (unsigned col = 0; col < MATRIX_SIZE; ++col) {
            const unsigned offset = (row * MATRIX_SIZE + col) * sizeof(uint32_t);
            for (unsigned repeat = 0; repeat < MATRIX_REPEATS; ++repeat)
                word(MATRIX_A + repeat * MATRIX_BYTES + offset) = row + col + repeat;
            word(MATRIX_B + offset) = (row + 1) * (col + 2);
        }
    }
    Dut dut;
    PORT(run_reset) = 1;
    PORT(rsp_valid) = PORT(rsp_tag) = PORT(dcr_valid) = PORT(dcr_address) = PORT(dcr_data) = 0;
    for (unsigned lane = 0; lane < 4; ++lane) dut.rsp_data[lane] = 0;
    settle(dut);
    for (unsigned cycle = 0; cycle < 8; ++cycle) tick(dut);
    PORT(dcr_valid) = 1;
    PORT(dcr_address) = 1;
    PORT(dcr_data) = RAM_BASE;
    settle(dut);
    tick(dut);
    PORT(dcr_address) = 5;
    PORT(dcr_data) = 0;
    settle(dut);
    tick(dut);
    PORT(dcr_valid) = 0;
    PORT(run_reset) = 0;
    settle(dut);

    auto cycle = [](Dut& dut, Gpu& host, unsigned) {
        auto& responses = host.responses;
        PORT(rsp_valid) = !responses.empty();
        if (!responses.empty()) {
            PORT(rsp_tag) = responses.front().tag;
            for (unsigned lane = 0; lane < 4; ++lane) dut.rsp_data[lane] = responses.front().data[lane];
        }
        settle(dut);
        if (!responses.empty() && PORT(rsp_ready)) responses.pop_front();
        if (PORT(req_valid)) {
            const uint32_t address = uint32_t(PORT(req_address)) * 16;
            if (address < RAM_BASE || address >= RAM_BASE + sizeof(host.ram.data))
                throw std::runtime_error("unexpected device memory address");
            auto& line = host.ram[(address - RAM_BASE) / 16];
            if (PORT(req_write)) {
                ++host.writes;
                for (unsigned byte = 0; byte < 16; ++byte) {
                    if (!(PORT(req_mask) & (1u << byte))) continue;
                    const unsigned lane = byte / 4, shift = (byte % 4)*8;
                    const uint32_t mask = 255u << shift;
                    line[lane] = (line[lane] & ~mask) | (dut.req_data[lane] & mask);
                }
            } else {
                ++host.reads;
                responses.push_back({uint32_t(PORT(req_tag)), line});
            }
        }
        tick(dut);
        if (PORT(busy)) host.ran = true;
        return !PORT(busy) && host.ran && responses.empty();
    };
    auto marker = [](Dut& dut) -> std::optional<uint32_t> {
        if (PORT(req_valid)) return PORT(req_address);
        return {};
    };
    const auto start = std::chrono::steady_clock::now();
    const unsigned cycles = runCycles(dut, host, 15000000, cycle, marker);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    const auto reads = host.reads, writes = host.writes;
    if (cycles) {
        uint32_t checksum = 2166136261u;
        constexpr unsigned triangular = MATRIX_SIZE * (MATRIX_SIZE + 1) / 2;
        constexpr unsigned quadratic = MATRIX_SIZE * (MATRIX_SIZE - 1) * (MATRIX_SIZE + 1) / 3;
        for (unsigned repeat = 0; repeat < MATRIX_REPEATS; ++repeat) {
            for (unsigned row = 0; row < MATRIX_SIZE; ++row) {
                for (unsigned col = 0; col < MATRIX_SIZE; ++col) {
                    const unsigned offset = (row * MATRIX_SIZE + col) * sizeof(uint32_t);
                    const uint32_t actual = word(MATRIX_C + repeat * MATRIX_BYTES + offset);
                    const uint32_t expected = (col + 2) * ((row + repeat) * triangular + quadratic);
                    if (actual != expected) {
                        fprintf(stderr, "C[%u][%u,%u] = %u, expected %u\n", repeat, row, col, actual, expected);
                        return 1;
                    }
                    checksum = (checksum ^ actual) * 16777619u;
                }
            }
        }
        constexpr unsigned macs = MATRIX_REPEATS * MATRIX_SIZE * MATRIX_SIZE * MATRIX_SIZE;
        printf("BENCH_RESULT cycles=%u reads=%llu writes=%llu repeats=%u macs=%u checksum=0x%08x\n",
               cycles, (unsigned long long)reads, (unsigned long long)writes, unsigned(MATRIX_REPEATS), macs, checksum);
        printf("BENCH_SECONDS %.9f\nBENCH_PASS\n", seconds);
        return 0;
    }
    fprintf(stderr, "GPU timed out (busy=%d, reads=%llu, writes=%llu)\n",
            int(PORT(busy)), (unsigned long long)reads, (unsigned long long)writes);
    return 1;
}
EOF
    stage workload gpu_program
    run_args=("$run/workload.bin")
}

benchmark_main "$@"
