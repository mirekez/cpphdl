#pragma once
#include "cpphdl_support.h"
class Leaf : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<8>) data;   // input
    _PORT(cpphdl::logic<8>) result; // output
    cpphdl::reg<cpphdl::logic<8>> saved{};
    cpphdl::memory<cpphdl::logic<8>, 1, 4> memory;
    inline static constexpr cpphdl::logic<32> rom = 0x1729d30a;
    void _assign();
    void _work(bool);
    void _strobe();
    void initialize() {
        for (unsigned i = 0; i < 4; ++i)
            memory[i] = 0;
        memory.apply();
    }
};
