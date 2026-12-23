#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"

project=opentitan
block_simulation=1
report_fixture=opentitan-ibex
url=https://github.com/lowRISC/opentitan.git
revision=943f2b8a4fff787980709b5bb7d19163372c45e5
description='OpenTitan Earl Grey production branch, vendored Ibex CPU with 50 bare-metal 32x32 integer matrix multiplies.'

prepare_fixture() {
    local ibex=$source/hw/vendor/lowrisc_ibex/rtl
    local prim=$source/hw/ip/prim/rtl generic=$source/hw/ip/prim_generic/rtl
    {
        printf '%s\n' '+define+SYNTHESIS' '+define+RVFI' "+incdir+$prim" "+incdir+$ibex" \
            "+incdir+$source/hw/dv/sv/dv_utils"
        printf '%s\n' "$prim/"{prim_util_pkg,prim_mubi_pkg,prim_secded_pkg,prim_ram_1p_pkg,prim_count_pkg,prim_cipher_pkg}.sv
        printf '%s\n' "$ibex/ibex_pkg.sv"
        find "$ibex" -maxdepth 1 -name '*.sv' ! -name '*pkg.sv' ! -name '*tracer*' ! -name '*tracing*' | sort
        printf '%s\n' "$prim/"{prim_onehot_check,prim_onehot_enc,prim_onehot_mux,prim_count}.sv
        for name in buf flop; do
            sed "s/prim_generic_$name/prim_$name/g" "$generic/prim_generic_$name.sv" > "$run/prim_$name.sv"
            printf '%s\n' "$run/prim_$name.sv"
        done
        printf '%s\n' "$run/prim_clock_gating.sv"
        printf '%s\n' "$run/benchmark.sv"
    } > sources.f
    # This fixture ties test_en_i high, so the selected clock gate is always open.
    cat > prim_clock_gating.sv <<'EOF'
module prim_clock_gating(input clk_i, en_i, test_en_i, output clk_o);
    assign clk_o = clk_i;
endmodule
EOF
    cat > benchmark.sv <<'EOF'
module benchmark(
    input clk, rst_n,
    output instr_req, output [31:0] instr_addr,
    input instr_valid, input [31:0] instr_data,
    output data_req, data_write, output [3:0] data_mask,
    output [31:0] data_addr, data_out,
    input data_valid, input [31:0] data_in,
    output retire, output [31:0] pc, instruction, wb_data, output [4:0] wb_reg
);
    ibex_top dut (
        .clk_i(clk), .rst_ni(rst_n), .test_en_i(1'b1), .ram_cfg_i('0),
        .hart_id_i('0), .boot_addr_i('0),
        .instr_req_o(instr_req), .instr_gnt_i(1'b1), .instr_rvalid_i(instr_valid),
        .instr_addr_o(instr_addr), .instr_rdata_i(instr_data), .instr_rdata_intg_i('0), .instr_err_i(1'b0),
        .data_req_o(data_req), .data_gnt_i(1'b1), .data_rvalid_i(data_valid),
        .data_we_o(data_write), .data_be_o(data_mask), .data_addr_o(data_addr), .data_wdata_o(data_out),
        .data_rdata_i(data_in), .data_rdata_intg_i('0), .data_err_i(1'b0),
        .irq_software_i(1'b0), .irq_timer_i(1'b0), .irq_external_i(1'b0), .irq_fast_i('0), .irq_nm_i(1'b0),
        .scramble_key_valid_i(1'b0), .scramble_key_i('0), .scramble_nonce_i('0), .debug_req_i(1'b0),
        .fetch_enable_i(ibex_pkg::IbexMuBiOn), .scan_rst_ni(1'b1),
        .rvfi_valid(retire), .rvfi_pc_rdata(pc), .rvfi_insn(instruction),
        .rvfi_rd_addr(wb_reg), .rvfi_rd_wdata(wb_data)
    );
endmodule
EOF
    cat > runner.cpp <<'EOF'
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include "simulator.h"
#include "benchmark-blocks.h"

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    BenchCpu host;
    auto& ram = host.ram.data;
    std::ifstream image(argv[1], std::ios::binary);
    image.read(reinterpret_cast<char*>(ram.data() + 0x80), ram.size() - 0x80);
    if (!image.eof() || image.bad() || image.gcount() == 0) return 2;
    Dut dut;
    PORT(rst_n) = PORT(instr_valid) = PORT(instr_data) = PORT(data_valid) = PORT(data_in) = 0;
    settle(dut);
    for (unsigned i = 0; i < 8; ++i) tick(dut);
    PORT(rst_n) = 1;
    settle(dut);
    auto cycle = [](Dut& dut, BenchCpu& host, unsigned cycles) {
        const bool fetch = PORT(instr_req), access = PORT(data_req), write = PORT(data_write);
        const uint32_t insn = fetch ? host.load(PORT(instr_addr)) : 0;
        const uint32_t address = PORT(data_addr), data = PORT(data_out);
        const unsigned mask = PORT(data_mask);
        const bool mailbox = access && write && address == 0x40000000;
        const uint32_t response = access && !write ? host.load(address) : 0;
        tick(dut);
        // Present the next bus response before settling. RVFI reports the
        // registered retirement from the edge just committed.
        PORT(instr_valid) = fetch;
        PORT(instr_data) = insn;
        PORT(data_valid) = access;
        PORT(data_in) = response;
        settle(dut);
        if (PORT(retire)) {
            ++host.commits;
            host.hash(PORT(pc)); host.hash(PORT(instruction)); host.hash(PORT(wb_reg)); host.hash(PORT(wb_data));
        }
        if (access && write && !mailbox) host.store(address, mask, data);
        if (mailbox && mask == 1) host.console.push_back(char(data));
        if (mailbox && mask == 15) {
            host.passed = data == 256;
            return true;
        }
        return false;
    };
    auto marker = [](Dut& dut) -> std::optional<uint32_t> {
        if (PORT(retire)) return PORT(pc);
        return {};
    };
    const auto started = std::chrono::steady_clock::now();
    const unsigned cycles = runCycles(dut, host, 100000000, cycle, marker);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
    if (!cycles) { fprintf(stderr, "simulation timed out\n"); return 1; }
    fputs(host.console.c_str(), stdout);
    if (!host.passed || host.console != "CVA6_MMUL size=32 repeats=50 macs=1638400 checksum=0xd237bdc5\nPASSED\n") return 1;
    printf("BENCH_RESULT cycles=%u commits=%llu trace=%016llx checksum=0xd237bdc5\n",
           cycles, (unsigned long long)host.commits, (unsigned long long)host.digest);
    printf("BENCH_SECONDS %.9f\nBENCH_PASS\n", seconds);
    return 0;
}
EOF
    local -a rv32_workload_flags=(-DMATRIX_REPEATS=50)
    stage workload rv32_program 0x80 0x40000000
    run_args=("$run/workload.bin")
}

benchmark_main "$@"
