#pragma once
#include "cpphdl_support.h"
class Leaf;
class Parent : public cpphdl::Module {
  public:
    _PORT(cpphdl::logic<8>) data;    // input
    _PORT(cpphdl::logic<2>) enable;  // input
    _PORT(cpphdl::logic<1>) reset;   // input
    _PORT(cpphdl::logic<16>) result; // output
  private:
    Leaf* inst_left;
    Leaf* inst_right;

  public:
    Parent();
    ~Parent();
    void _assign();
    void _work(bool);
    void _strobe();
    void initialize();
};
