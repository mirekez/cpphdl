#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"

project=serv
url=https://github.com/olofk/serv.git
revision=f200eb2ed7b69ac1c6b8eddd47654522aeee5ce8
description='SERV RV32I, using the upstream Wishbone core to run five 32x32 matrix multiplies.'

prepare_fixture() {
    local rtl
    while IFS= read -r rtl; do
        printf '%s/%s\n' "$source" "$rtl"
    done < <(sed -nE 's|^ +-[[:space:]]+(rtl/[^[:space:]]+[.]v)[[:space:]]*$|\1|p' "$source/serv.core") > sources.f
    printf '%s\n' "$run/benchmark.sv" >> sources.f
    cat > benchmark.sv <<'EOF'
module benchmark (
    input clk, reset,
    output [31:0] instr_addr,
    output instr_req,
    input [31:0] instr_data,
    input instr_ack,
    output [31:0] data_addr, write_data,
    output [3:0] byte_select,
    output write_enable, data_req,
    input [31:0] read_data,
    input data_ack
);
    serv_rf_top core (
        .clk(clk), .i_rst(reset), .i_timer_irq(1'b0),
        .o_ibus_adr(instr_addr), .o_ibus_cyc(instr_req),
        .i_ibus_rdt(instr_data), .i_ibus_ack(instr_ack),
        .o_dbus_adr(data_addr), .o_dbus_dat(write_data), .o_dbus_sel(byte_select),
        .o_dbus_we(write_enable), .o_dbus_cyc(data_req),
        .i_dbus_rdt(read_data), .i_dbus_ack(data_ack),
        .o_ext_rs1(), .o_ext_rs2(), .o_ext_funct3(),
        .i_ext_rd(32'b0), .i_ext_ready(1'b0), .o_mdu_valid()
    );
endmodule
EOF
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
#include "simulator.h"

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    constexpr uint32_t mailbox = 0x10000000;
    std::array<uint8_t, 0x20000> ram{};
    std::ifstream image(argv[1], std::ios::binary);
    image.read(reinterpret_cast<char*>(ram.data()), ram.size());
    if (!image.eof() || image.bad() || image.gcount() == 0) return 2;
    auto check_address = [&](uint32_t address) {
        if (address % 4 || address > ram.size() - 4)
            throw std::runtime_error("invalid Wishbone RAM address " + std::to_string(address));
    };
    auto load = [&](uint32_t address) {
        check_address(address);
        uint32_t value = 0;
        for (unsigned lane = 0; lane < 4; ++lane)
            value |= uint32_t(ram[address + lane]) << (8 * lane);
        return value;
    };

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

    std::string console;
    uint64_t fetches = 0, reads = 0, writes = 0;
    uint64_t digest = UINT64_C(14695981039346656037);
    auto hash = [&](uint32_t word) { digest = (digest ^ word) * UINT64_C(1099511628211); };
    const auto started = std::chrono::steady_clock::now();
    for (unsigned cycles = 1; cycles <= 1500000000; ++cycles) {
        const bool fetch = PORT(instr_req);
        const bool access = PORT(data_req);
        const bool write = access && PORT(write_enable);
        const uint32_t instr_address = PORT(instr_addr);
        const uint32_t data_address = PORT(data_addr);
        const uint32_t write_value = PORT(write_data);
        const unsigned select = PORT(byte_select);
        const uint32_t instr = fetch ? load(instr_address) : 0;
        const uint32_t data = access && !write ? load(data_address) : 0;

        PORT(instr_ack) = fetch;
        PORT(instr_data) = instr;
        PORT(data_ack) = access;
        PORT(read_data) = data;
        settle(dut);
        tick(dut);

        if (fetch) {
            ++fetches;
            hash(cycles); hash(0); hash(instr_address); hash(instr);
        }
        if (!access) continue;
        if (!write) {
            ++reads;
            hash(cycles); hash(1); hash(data_address); hash(select); hash(data);
            continue;
        }
        ++writes;
        hash(cycles); hash(2); hash(data_address); hash(select);
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (select & (1u << lane)) hash(uint8_t(write_value >> (8 * lane)));
        }
        if (data_address == mailbox) {
            if (select == 1) {
                console.push_back(char(write_value));
                continue;
            }
            const double seconds = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - started).count();
            fputs(console.c_str(), stdout);
            if (select != 15 || write_value != 256 || console !=
                "CVA6_MMUL size=32 repeats=5 macs=163840 checksum=0xe33a45c5\nPASSED\n")
                return 1;
            printf("BENCH_RESULT cycles=%u fetches=%" PRIu64 " reads=%" PRIu64 " writes=%" PRIu64
                   " wishbone_trace=%016" PRIx64 " checksum=0xe33a45c5\n",
                   cycles, fetches, reads, writes, digest);
            printf("BENCH_SECONDS %.9f\nBENCH_PASS\n", seconds);
            return 0;
        }
        check_address(data_address);
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (select & (1u << lane)) ram[data_address + lane] = uint8_t(write_value >> (8 * lane));
        }
    }
    fprintf(stderr, "SERV workload timed out after %" PRIu64 " instruction fetches\n", fetches);
    return 1;
}
EOF
}

benchmark_main "$@"
