#pragma once
#include "cpphdl_support.h"
class Host;
class HostTop : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<8>) data;    // input
    _PORT(cpphdl::logic<1>) enable;  // input
    _PORT(cpphdl::logic<1>) reset;   // input
    _PORT(cpphdl::logic<16>) result; // output
    Host* inst_host;
    cpphdl::reg<cpphdl::logic<8>> saved{};
    HostTop();
    ~HostTop();
    void _assign();
    void _work(bool);
    void _strobe();
};
