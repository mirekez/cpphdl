#pragma once
#include "CombHost.h"
namespace firtool_cpphdl_runtime {
inline void configure(int, char**) {}
inline uint32_t exitCode() {
    if (host_ticks != host_strobes)
        throw std::runtime_error("work/strobe count mismatch");
    if (host_ticks != unsigned(_system_clock))
        throw std::runtime_error("extra work during settling");
    return host_ticks == 64 ? 1 : 0;
}
}
