#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$script_dir/../benchmark-sv.sh"

project=serv
source "$script_dir/../benchmark-wishbone.sh"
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
    prepare_wishbone 32 5 0xe33a45c5
}

benchmark_main "$@"
