#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"

project=veer-eh2
url=https://github.com/chipsalliance/Cores-VeeR-EH2.git
revision=32bdfe24c0194a5b625a70624144e4c6dec5f682
description='VeeR EH2 default_mt AXI4, 8 KiB instruction cache, hart 0 running five 32x32 matrix multiplies.'

configure_veer() {
    sed -e 's/^use JSON;/use JSON::PP;/' -e 's/JSON->new/JSON::PP->new/' \
        "$source/configs/veer.config" > "$run/configure.pl"
    RV_ROOT="$source" BUILD_PATH="$run/config" perl "$run/configure.pl" -target=default_mt \
        -set=build_axi4 -set=iccm_enable=0 -set=dccm_enable=0 \
        -set=icache_size=8 -set=btb_size=32 -set=bht_size=64
}

prepare_fixture() {
    mkdir -p config
    stage configure-veer configure_veer
    printf '\n`undef RV_ASSERT_ON\n' >> config/common_defines.vh
    # A function-like macro requires the opening parenthesis next to its name.
    sed 's/`define DCCM_BANK (/`define DCCM_BANK(/' \
        "$source/design/lsu/eh2_lsu_dccm_mem.sv" > "$run/eh2_lsu_dccm_mem.sv"
    {
        printf '%s\n' '+define+SYNTHESIS' '+define+RV_OPENSOURCE' "+incdir+$run/config" \
            "+incdir+$source/design/include" "$run/config/common_defines.vh" \
            "$source/design/include/eh2_def.sv" "$run/config/eh2_pdef.vh"
        sed -e '1d' -e "s|\$RV_ROOT/design/lsu/eh2_lsu_dccm_mem.sv|$run/eh2_lsu_dccm_mem.sv|" \
            -e "s|\$RV_ROOT|$source|g" "$source/design/flist"
        printf '%s\n' "$run/benchmark.sv"
    } > sources.f
    # Reuse the upstream tb_top's core connections. The host replaces the
    # simulation-only mailboxes, memory arrays, tracing and JTAG server.
    python3 - "$source/testbench/tb_top.sv" > benchmark.sv <<'PY'
import re
import sys
from pathlib import Path

rtl = Path(sys.argv[1]).read_text()
signals = rtl[rtl.index("    logic                       rst_l;"):rtl.index("    string                          abi_reg")]
instance = re.search(r"^eh2_veer_wrapper rvtop \(.*?^\);", rtl, re.M | re.S).group()
print("""module benchmark(
    input clk, rst_n,
    output fetch, output [31:0] instr_addr, input [63:0] instr_data,
    output read_mem, output [31:0] data_addr, input [63:0] data_in,
    output write_mem, output [31:0] write_addr, output [63:0] write_data, output [7:0] write_mask,
    output [1:0] retire, output [31:0] pc0, pc1, insn0, insn1
);""")
print(signals)
print("""
    wire tck = 1'b0, tms = 1'b0, tdi = 1'b0, tdo, trstn = rst_n;
    assign rst_l = rst_n;
    assign porst_l = rst_n;
    assign reset_vector = '0;
    assign nmi_vector = 32'hee000000;
    assign jtag_id = 31'h08000045;
    assign nmi_int = 1'b0;
    assign retire = trace_rv_i_valid_ip[0];
    assign {pc1,pc0} = trace_rv_i_address_ip[0];
    assign {insn1,insn0} = trace_rv_i_insn_ip[0];
""")
print(instance.replace("core_clk", "clk"))
print("""
    assign fetch = ifu_axi_arvalid;
    assign instr_addr = {ifu_axi_araddr[31:3], 3'b0};
    assign read_mem = lsu_axi_arvalid;
    assign data_addr = {lsu_axi_araddr[31:3], 3'b0};
    assign write_mem = lsu_axi_awvalid && lsu_axi_wvalid;
    assign write_addr = {lsu_axi_awaddr[31:3], 3'b0};
    assign write_data = lsu_axi_wdata;
    assign write_mask = lsu_axi_wstrb;

    assign ifu_axi_arready = 1'b1;
    assign ifu_axi_rresp = '0;
    assign ifu_axi_rlast = 1'b1;
    assign lsu_axi_arready = 1'b1;
    assign lsu_axi_awready = 1'b1;
    assign lsu_axi_wready = 1'b1;
    assign lsu_axi_rresp = '0;
    assign lsu_axi_rlast = 1'b1;
    assign lsu_axi_bresp = '0;
    assign sb_axi_awready = 1'b0;
    assign sb_axi_wready = 1'b0;
    assign sb_axi_bvalid = 1'b0;
    assign sb_axi_bresp = '0;
    assign sb_axi_bid = '0;
    assign sb_axi_arready = 1'b0;
    assign sb_axi_rvalid = 1'b0;
    assign sb_axi_rdata = '0;
    assign sb_axi_rresp = '0;
    assign sb_axi_rid = '0;
    assign sb_axi_rlast = 1'b0;
    assign dma_axi_awvalid = 1'b0;
    assign dma_axi_awid = '0;
    assign dma_axi_awaddr = '0;
    assign dma_axi_awsize = '0;
    assign dma_axi_awprot = '0;
    assign dma_axi_awlen = '0;
    assign dma_axi_awburst = '0;
    assign dma_axi_wvalid = 1'b0;
    assign dma_axi_wdata = '0;
    assign dma_axi_wstrb = '0;
    assign dma_axi_wlast = 1'b0;
    assign dma_axi_bready = 1'b1;
    assign dma_axi_arvalid = 1'b0;
    assign dma_axi_arid = '0;
    assign dma_axi_araddr = '0;
    assign dma_axi_arsize = '0;
    assign dma_axi_arprot = '0;
    assign dma_axi_arlen = '0;
    assign dma_axi_arburst = '0;
    assign dma_axi_rready = 1'b1;

    logic fetch_response, load_response, store_response;
    logic [63:0] fetch_result, load_result;
    logic [`RV_IFU_BUS_TAG-1:0] fetch_id;
    logic [`RV_LSU_BUS_TAG-1:0] load_id, store_id;
    assign ifu_axi_rvalid = fetch_response;
    assign ifu_axi_rid = fetch_id;
    assign ifu_axi_rdata = fetch_result;
    assign lsu_axi_rvalid = load_response;
    assign lsu_axi_rid = load_id;
    assign lsu_axi_rdata = load_result;
    assign lsu_axi_bvalid = store_response;
    assign lsu_axi_bid = store_id;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            fetch_response <= 0;
            load_response <= 0;
            store_response <= 0;
        end else begin
            fetch_response <= fetch;
            load_response <= read_mem;
            store_response <= write_mem;
        end
    end
    always @(posedge clk) begin
        fetch_id <= ifu_axi_arid;
        load_id <= lsu_axi_arid;
        store_id <= lsu_axi_awid;
        fetch_result <= instr_data;
        load_result <= data_in;
    end
endmodule
""")
PY
    cat > runner.cpp <<'EOF'
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include "simulator.h"
#ifdef NATIVE
#define GET64(name) (uint64_t(dut.name[1]) << 32 | dut.name[0])
#define SET64(name, value) do { dut.name[0] = uint32_t(value); dut.name[1] = (value) >> 32; } while (false)
#else
#define GET64(name) dut.name
#define SET64(name, value) dut.name = value
#endif

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::array<uint8_t, 0x20000> ram{};
    std::ifstream image(argv[1], std::ios::binary);
    image.read(reinterpret_cast<char*>(ram.data()), ram.size());
    if (!image.eof() || image.bad() || image.gcount() == 0) return 2;
    auto load = [&](uint32_t address) {
        if (address > ram.size() - 8) throw std::runtime_error("invalid RAM address");
        uint64_t value = 0;
        for (unsigned b = 0; b < 8; ++b) value |= uint64_t(ram[address+b]) << (8*b);
        return value;
    };
    Dut dut;
    PORT(rst_n) = 0;
    SET64(instr_data, uint64_t(0));
    SET64(data_in, uint64_t(0));
    settle(dut);
    for (unsigned i = 0; i < 8; ++i) tick(dut);
    PORT(rst_n) = 1;
    settle(dut);
    std::string console;
    uint64_t commits = 0, digest = 14695981039346656037ull;
    auto hash = [&](uint32_t word) { digest = (digest ^ word) * 1099511628211ull; };
    const auto started = std::chrono::steady_clock::now();
    for (unsigned cycles = 1; cycles <= 15000000; ++cycles) {
        const uint64_t fetch = PORT(fetch) ? load(PORT(instr_addr)) : 0;
        const uint64_t data = PORT(read_mem) ? load(PORT(data_addr)) : 0;
        SET64(instr_data, fetch);
        SET64(data_in, data);
        const bool write = PORT(write_mem);
        const uint32_t address = PORT(write_addr);
        const uint64_t value = GET64(write_data);
        const unsigned mask = PORT(write_mask);
        settle(dut);
        tick(dut);
        if (PORT(retire) & 1) { ++commits; hash(PORT(pc0)); hash(PORT(insn0)); }
        if (PORT(retire) & 2) { ++commits; hash(PORT(pc1)); hash(PORT(insn1)); }
        if (!write) continue;
        if (address == 0xd0580000) {
            if (mask == 1) console.push_back(char(value));
            if (mask == 15) {
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
                fputs(console.c_str(), stdout);
                if (uint32_t(value) != 256 || console != "CVA6_MMUL size=32 repeats=5 macs=163840 checksum=0xe33a45c5\nPASSED\n") return 1;
                printf("BENCH_RESULT cycles=%u commits=%llu trace=%016llx checksum=0xe33a45c5\n",
                       cycles, (unsigned long long)commits, (unsigned long long)digest);
                printf("BENCH_SECONDS %.9f\nBENCH_PASS\n", seconds);
                return 0;
            }
        } else {
            if (address > ram.size() - 8) return 1;
            for (unsigned lane = 0; lane < 8; ++lane) {
                if ((mask >> lane) & 1) ram[address+lane] = value >> (8*lane);
            }
        }
    }
    fprintf(stderr, "timeout after %llu retirements\n", (unsigned long long)commits);
    return 1;
}
EOF
    stage workload rv32_program 0 0xd0580000
    run_args=("$run/workload.bin")
}

benchmark_main "$@"
