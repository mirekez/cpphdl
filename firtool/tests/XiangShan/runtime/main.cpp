#include "runtime.h"

#ifdef XIANGSHAN_NATIVE_GRAPH
#include "graph_hosts.h"
#include <cpphdl_graph_affinity.h>
#include <array>
#else
#include "SimTop.h"
#ifdef XIANGSHAN_OPTIMIZE_COMBS
#include "SimTop_optimized_combs.h"
#endif
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>

long _system_clock = 0;

namespace {
#ifdef XIANGSHAN_NATIVE_GRAPH
// The pool already exists. Run one fixed-lane job so each persistent
// worker (including the caller) can pin itself before the first reset.
template<class Model>
void pin_graph(const Model& model) {
  const char* value = std::getenv("XIANGSHAN_NATIVE_PIN");
  if (!value || std::string_view(value) == "0") return;
  if (std::string_view(value) != "1")
    throw std::invalid_argument("XIANGSHAN_NATIVE_PIN must be 0 or 1");
  if constexpr (requires { model.__cpphdl_threads; }) {
#ifdef __linux__
    namespace topology = cpphdl::graph_runtime::affinity_detail;
    constexpr unsigned lanes = Model::__cpphdl_thread_count;
    struct Placement {
      std::array<int, lanes> cpu{}, error{};
    } placement;
    auto available = topology::currentMask();
    unsigned count = 0;
    for (int cpu = 0; cpu < CPU_SETSIZE && count < lanes; ++cpu) {
      if (!CPU_ISSET(cpu, &available)) continue;
      placement.cpu[count++] = cpu;
      const auto siblings = topology::siblings(cpu);
      for (int sibling = cpu; sibling < CPU_SETSIZE; ++sibling)
        if (CPU_ISSET(sibling, &siblings)) CPU_CLR(sibling, &available);
    }
    if (count != lanes)
      throw std::runtime_error("XIANGSHAN_NATIVE_PIN needs one allowed physical core per lane");
    model.__cpphdl_threads->run(&placement, [](void* data, auto&, unsigned lane, uint32_t) noexcept {
      auto& p = *static_cast<Placement*>(data);
      cpu_set_t mask;
      CPU_ZERO(&mask);
      CPU_SET(p.cpu[lane], &mask);
      p.error[lane] = pthread_setaffinity_np(pthread_self(), sizeof(mask), &mask);
    });
    for (int error : placement.error)
      if (error) throw std::system_error(error, std::generic_category(), "XiangShan lane affinity");
    std::printf("XiangShan lane CPUs:");
    for (int cpu : placement.cpu) std::printf(" %d", cpu);
    std::putchar('\n');
#else
    throw std::runtime_error("XIANGSHAN_NATIVE_PIN requires Linux");
#endif
  }
}

// Count the adaptive decision before the step: the flag is updated for the
// next commit, whereas activity is available only after the workers join.
template<class Model>
void step_graph(GraphSimulation& top, const Model& model, bool resetting) {
  static const bool report = [] {
    const char* value = std::getenv("XIANGSHAN_NATIVE_STATS");
    if (!value || std::string_view(value) != "1") return false;
    if constexpr (!requires(const Model& m) { m.__cpphdl_serial_by_phase; })
      std::puts("XiangShan graph: no adaptive dispatch in this build");
    return true;
  }();
  if constexpr (requires { model.__cpphdl_serial_by_phase; model.__cpphdl_activity; }) {
    if (report) {
      struct Stats {
        uint64_t steps = 0, serial = 0;
        uint64_t nodes[Model::__cpphdl_task_count]{};
        ~Stats() {
          std::printf("XiangShan graph steps (including reset): %llu serial, %llu parallel; active nodes by task:",
                      static_cast<unsigned long long>(serial), static_cast<unsigned long long>(steps - serial));
          for (auto count : nodes)
            std::printf(" %llu", static_cast<unsigned long long>(count));
          std::putchar('\n');
        }
      };
      static Stats stats;
      const auto policy = model.__cpphdl_dispatch_policy;
      using Policy = decltype(policy);
      const bool serial = policy == Policy::Serial ||
                          (policy == Policy::Automatic && model.__cpphdl_serial_by_phase[true]);
      top.step(resetting);
      ++stats.steps;
      stats.serial += serial;
      for (unsigned i = 0; i < Model::__cpphdl_task_count; ++i)
        stats.nodes[i] += model.__cpphdl_activity[i].nodes;
      return;
    }
  }
  top.step(resetting);
}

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
  static auto top = [] {
    auto sim = std::make_unique<GraphSimulation>();
    pin_graph(sim->graph());
    return sim;
  }();
  step_graph(*top, top->graph(), resetting);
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
  if (argc == 2 && std::string_view(argv[1]) == "--build-info") {
    std::puts("XiangShan runtime options: XIANGSHAN_NATIVE_PIN XIANGSHAN_NATIVE_STATS");
    return 0;
  }
#endif
  return xiangshan::run(argc, argv, simulate);
}
