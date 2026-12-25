#pragma once
#include "cpphdl_support.h"
#include <stdexcept>
inline unsigned host_ticks = 0, host_strobes = 0;
class CombHost : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<8>) data;   // input
    _PORT(cpphdl::logic<8>) result; // output
    void* cpphdlExternalState;
    unsigned expected = 0, unstable = 0;
    void _assign() { result = _ASSIGN(cpphdl::logic<8>((uint64_t(data()) + 1) ^ unstable)); }
    void _work(bool reset) {
        if (!reset && uint64_t(data()) != expected)
            throw std::runtime_error("combinational host introduced a clock of latency");
        expected = reset ? 0 : (expected + 1) & 255;
        ++host_ticks;
    }
    void _strobe() { ++host_strobes; }
};
