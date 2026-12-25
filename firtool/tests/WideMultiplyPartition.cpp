#include "WideMultiply.cpp"
class Partition : public cpphdl::Module {
  public:
    WideMultiply dut;
    _PORT(cpphdl::logic<108>) lhs_in, rhs_in, product_out;
    void _assign() {
        dut.lhs = _ASSIGN(lhs_in());
        dut.rhs = _ASSIGN(rhs_in());
        dut._assign();
        product_out = _ASSIGN(dut.product());
    }
    void _work(bool reset) { dut._work(reset); }
    void _strobe() { dut._strobe(); }
};
extern Partition cpphdl_top;
