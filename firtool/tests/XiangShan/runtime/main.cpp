#include "runtime.h"

#ifdef XIANGSHAN_NATIVE_GRAPH
#include "graph_hosts.h"
#else
#include "SimTop.h"
#ifdef XIANGSHAN_OPTIMIZE_COMBS
#include "SimTop_optimized_combs.h"
#endif
#endif

#include <cstdio>
#include <memory>
#include <string_view>

long _system_clock = 0;

namespace {
#ifdef XIANGSHAN_NATIVE_GRAPH
template<class Model>
void print_build_info() {
  unsigned threads = 1;
  if constexpr (requires { Model::__cpphdl_thread_count; })
    threads = Model::__cpphdl_thread_count;
  std::printf("XiangShan native graph: threads=%u delta-memoization=%s write-tracking=%s "
              "owned-memories=%s active-hosts=%u\n", threads,
              Model::__cpphdl_delta_memoization ? "on" : "off",
              Model::__cpphdl_write_tracking ? "on" : "off",
              Model::__cpphdl_owned_memories ? "on" : "off", GraphSimulation::active_host_count);
}
#endif

void simulate(uint64_t cycle) {
  const bool resetting = cycle < xiangshan::reset_cycles;
  ++_system_clock;
#ifdef XIANGSHAN_NATIVE_GRAPH
  static auto top = std::make_unique<GraphSimulation>();
  top->step(resetting);
#else
  static auto top = std::make_unique<SimTop>();
  static const cpphdl::logic<1> high = 1, low = 0;
  static const cpphdl::logic<8> zero_byte = 0;
  static const cpphdl::logic<64> zero_word = 0;
  static cpphdl::logic<1> reset;
  if (cycle == 0) {
    top->clock = [] { return &high; };
    top->reset = [] { return &reset; };
    top->difftest_uart_in_ch = [] { return &zero_byte; };
    top->difftest_logCtrl_begin = [] { return &zero_word; };
    top->difftest_logCtrl_end = [] { return &zero_word; };
    top->difftest_logCtrl_level = [] { return &zero_word; };
    top->difftest_perfCtrl_clean = [] { return &low; };
    top->difftest_perfCtrl_dump = [] { return &low; };
#ifdef XIANGSHAN_OPTIMIZE_COMBS
    bind_optimized_ports(*top);
#else
    top->_assign();
#endif
  }
  reset = resetting;
#ifdef XIANGSHAN_OPTIMIZE_COMBS
  calc_all(*top, false);
#endif
  if (!resetting && top->difftest_uart_out_valid())
    xiangshan::uart_byte(static_cast<unsigned>(top->difftest_uart_out_ch()));
#ifdef XIANGSHAN_OPTIMIZE_COMBS
  commit_optimized_regs(*top);
#else
  top->_work(false);
  top->_strobe();
#endif
#endif
}
} // namespace

int main(int argc, char** argv) {
#ifdef XIANGSHAN_NATIVE_GRAPH
  print_build_info<cpphdl_native::Model>();
  if (argc == 2 && std::string_view(argv[1]) == "--build-info")
    return 0;
#endif
  return xiangshan::run(argc, argv, simulate);
}
