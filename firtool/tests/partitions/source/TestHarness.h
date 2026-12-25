#pragma once
#include "cpphdl_support.h"
class CombHost;
class TestHarness : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<1>) clock; // input
    _PORT(cpphdl::logic<1>) reset; // input
    CombHost* inst_host;
    cpphdl::reg<cpphdl::logic<8>> saved{};
    TestHarness();
    ~TestHarness();
    void _assign();
    void _work(bool);
    void _strobe();
};
