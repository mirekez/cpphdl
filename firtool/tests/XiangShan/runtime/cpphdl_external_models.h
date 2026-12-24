#pragma once

#include "runtime.h"

#include <string_view>

namespace firtool_cpphdl_external {

struct MemoryPort {
  bool read = false;
  bool write = false;
  uint64_t data = 0;
  uint64_t write_index = 0;
  uint64_t write_data = 0;
  uint64_t write_mask = 0;
};

template<class Module>
void work(Module& module, bool) {
  constexpr std::string_view name = Module::cpphdl_external_name;
  if constexpr (name == "MemRWHelper") {
    auto& port = module.template cpphdl_external_state<MemoryPort>();
    port.read = static_cast<bool>(module.r_enable());
    if (port.read)
      port.data = xiangshan::read_ram(static_cast<uint64_t>(module.r_index()));
    port.write = static_cast<bool>(module.w_enable());
    if (port.write) {
      port.write_index = static_cast<uint64_t>(module.w_index());
      port.write_data = static_cast<uint64_t>(module.w_data());
      port.write_mask = static_cast<uint64_t>(module.w_mask());
    }
  } else if constexpr (name == "FlashHelper") {
    auto& port = module.template cpphdl_external_state<MemoryPort>();
    port.read = static_cast<bool>(module.r_en());
    if (port.read)
      port.data = xiangshan::read_flash(static_cast<uint32_t>(module.r_addr()));
  } else if constexpr (name == "DifftestTrapEvent") {
    if (module.enable() && module.io_hasTrap()) {
      xiangshan::report_trap(static_cast<uint64_t>(module.io_code()),
                            static_cast<uint64_t>(module.io_pc()),
                            static_cast<uint64_t>(module.io_cycleCnt()));
    }
  }
}

template<class Module>
void strobe(Module& module) {
  constexpr std::string_view name = Module::cpphdl_external_name;
  if constexpr (name == "MemRWHelper" || name == "FlashHelper") {
    auto& port = module.template cpphdl_external_state<MemoryPort>();
    if (port.read)
      module.cpphdl_drive_r_data(port.data);
    if (port.write)
      xiangshan::write_ram(port.write_index, port.write_data, port.write_mask);
    port.read = false;
    port.write = false;
  }
}

} // namespace firtool_cpphdl_external
