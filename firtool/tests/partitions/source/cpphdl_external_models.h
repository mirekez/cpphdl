#pragma once
#include "CombHost.h"
#include <cstdlib>
namespace firtool_cpphdl_external {
inline void eval(CombHost& host) {
    if (std::getenv("TEST_UNSTABLE_HOST"))
        host.unstable ^= 1;
}
}
