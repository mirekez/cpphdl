#pragma once
#include "cpphdl_support.h"
class Host : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<8>) data;   // input
    _PORT(cpphdl::logic<1>) enable; // input
    _PORT(cpphdl::logic<8>) result; // output
    void* cpphdlExternalState;
    cpphdl::logic<8> value = 0, next = 0;
    void _assign() { result = _ASSIGN(value); }
    void _work(bool reset) { next = reset ? cpphdl::logic<8>(0) : data(); }
    void _strobe() { value = next; }
};
