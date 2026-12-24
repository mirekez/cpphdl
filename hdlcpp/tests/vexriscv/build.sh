#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"
source "$script_dir/../benchmark-wishbone.sh"

project=vexriscv
url=https://github.com/litex-hub/pythondata-cpu-vexriscv.git
revision=642ecfed1c84460555d6d803d660cc60cfc1ecb6
description='VexRiscv Min RV32I, running an integer matrix multiply over Wishbone.'
benchmark_defaults "$project"
avoid_oversubscribed_spins=1
short_workload=${VEXRISCV_SHORT:-0}
[[ $short_workload == 0 || $short_workload == 1 ]] || die 'VEXRISCV_SHORT must be 0 or 1'

# Use the CMake test toolchain's host runtime policy in both backends.
test_cxx="$script_dir/../../../build/test-toolchain/cxx"
if [[ -z ${CPPHDL_CXX:-} && -x $test_cxx ]]; then CPPHDL_CXX=$test_cxx; fi
if [[ -n ${CPPHDL_CXX:-} ]]; then
    CPPHDL_CXX=$(find_tool "$CPPHDL_CXX")
    export MAKEFLAGS="${MAKEFLAGS:-} CXX=$CPPHDL_CXX LINK=$CPPHDL_CXX"
fi

prepare_fixture() {
    # The Min core has no compressed instructions. SpinalHDL leaves its
    # unused isRvc flag floating; give both two-state backends the same RTL.
    sed '/wire .*IBusSimplePlugin_rspJoin_fetchRsp_isRvc;$/a\  assign IBusSimplePlugin_rspJoin_fetchRsp_isRvc = 0;' \
        "$source/pythondata_cpu_vexriscv/verilog/VexRiscv_Min.v" > VexRiscv.v
    printf '%s\n' "$run/VexRiscv.v" "$run/benchmark.sv" > sources.f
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
    wire i_cyc, i_stb, d_cyc, d_stb;
    wire [29:0] i_word, d_word;
    assign instr_req = i_cyc && i_stb;
    assign data_req = d_cyc && d_stb;
    assign instr_addr = {i_word, 2'b00};
    assign data_addr = {d_word, 2'b00};
    VexRiscv core (
        .clk(clk), .reset(reset), .externalResetVector(32'b0),
        .timerInterrupt(1'b0), .softwareInterrupt(1'b0), .externalInterruptArray(32'b0),
        .iBusWishbone_CYC(i_cyc), .iBusWishbone_STB(i_stb), .iBusWishbone_ADR(i_word),
        .iBusWishbone_DAT_MISO(instr_data), .iBusWishbone_ACK(instr_ack), .iBusWishbone_ERR(1'b0),
        .iBusWishbone_WE(), .iBusWishbone_DAT_MOSI(), .iBusWishbone_SEL(),
        .iBusWishbone_CTI(), .iBusWishbone_BTE(),
        .dBusWishbone_CYC(d_cyc), .dBusWishbone_STB(d_stb), .dBusWishbone_ADR(d_word),
        .dBusWishbone_DAT_MISO(read_data), .dBusWishbone_ACK(data_ack), .dBusWishbone_ERR(1'b0),
        .dBusWishbone_WE(write_enable), .dBusWishbone_DAT_MOSI(write_data),
        .dBusWishbone_SEL(byte_select), .dBusWishbone_CTI(), .dBusWishbone_BTE()
    );
endmodule
EOF
    if ((short_workload)); then
        prepare_wishbone 4 1 0x48b4410d
    else
        prepare_wishbone 32 10 0xd6d5c5c5
    fi
}

benchmark_main "$@"
