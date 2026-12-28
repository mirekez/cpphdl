#include "model_api.h"
#include "cpphdl.h"

#define private public
#include "all_generated.h"
#include "cpphdl_optimized_externs.h"
#undef private
#ifdef CVA6_OPTIMIZE_COMBS
#include "cpphdl_opt_t0_optimized_combs.h"
#endif

namespace {
cpphdl_opt_t0* cva6Dut;
cpphdl::logic<1> cva6ResetN = 0, cva6Rtc = 0;

auto& modelMemory() {
    return cva6Dut->i_sram.i_tc_sram_wrapper[0].i_tc_sram.sram;
}
} // namespace

void cpphdl_model_create() {
    cva6Dut = cpphdl_optimized_root_create();
    cva6Dut->rst_ni_in = _ASSIGN_REG(cva6ResetN);
    cva6Dut->rtc_i_in = _ASSIGN_REG(cva6Rtc);
    cpphdl_optimized_root_assign_abi(cva6Dut);
#ifdef CVA6_OPTIMIZE_COMBS
    cpphdl_optimized_bind_ports_abi(cva6Dut);
#endif
}

void cpphdl_model_set_reset(bool value) { cva6ResetN = value; }
void cpphdl_model_set_rtc(bool value) { cva6Rtc = value; }

void cpphdl_model_strobe() {
#ifdef CVA6_OPTIMIZE_COMBS
    commit_optimized_regs(*cva6Dut);
#else
    cpphdl_optimized_root_strobe(*cva6Dut);
#endif
}

void cpphdl_model_work(bool reset) {
#ifdef CVA6_OPTIMIZE_COMBS
    calc_all(*cva6Dut, reset);
#else
    cpphdl_optimized_root_work(*cva6Dut, reset);
#endif
}

void cpphdl_model_write_byte(uint64_t offset, uint8_t value) {
    auto& word = modelMemory().data[offset / 8][0];
    const unsigned shift = (offset % 8) * 8;
    word = cpphdl::logic<64>((uint64_t(word) & ~(0xffull << shift)) | (uint64_t(value) << shift));
}

void cpphdl_model_apply_memory() { modelMemory().apply(); }

void cpphdl_model_configure(uint64_t maxCycles, uint32_t tohost)
{
    cva6Dut->i_rvfi_tracer.SIM_FINISH = static_cast<uint32_t>(maxCycles);
    cva6Dut->i_rvfi_tracer.TOHOST_ADDR = tohost;
    cva6Dut->debug_enable = 1;
}

std::size_t cpphdl_model_commit_lanes()
{
    return std::remove_reference_t<decltype(cva6Dut->i_cva6_rvfi.rvfi_instr_o)>::COUNT_VALUE;
}

CpphdlCommit cpphdl_model_commit(std::size_t lane)
{
    const auto& instructions = cva6Dut->i_cva6_rvfi.rvfi_instr_o;
    const auto source = std::as_const(instructions)[lane];
    return {
        .valid = static_cast<bool>(source.valid),
        .order = static_cast<uint64_t>(source.order),
        .pc = static_cast<uint32_t>(static_cast<uint64_t>(source.pc_rdata)),
        .nextPc = static_cast<uint32_t>(static_cast<uint64_t>(source.pc_wdata)),
        .insn = static_cast<uint32_t>(static_cast<uint64_t>(source.insn)),
        .cause = static_cast<uint32_t>(static_cast<uint64_t>(source.cause)),
        .data = static_cast<uint32_t>(static_cast<uint64_t>(source.rd_wdata)),
        .trap = static_cast<uint8_t>(static_cast<uint64_t>(source.trap)),
        .rd = static_cast<uint8_t>(static_cast<uint64_t>(source.rd_addr)),
    };
}

uint32_t cpphdl_model_exit()
{
    return static_cast<uint32_t>(static_cast<uint64_t>(cva6Dut->exit_o_out()));
}
