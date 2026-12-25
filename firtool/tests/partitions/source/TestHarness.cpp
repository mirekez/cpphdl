#include "TestHarness.h"
#include "CombHost.h"
TestHarness::TestHarness() { inst_host = new CombHost(); }
TestHarness::~TestHarness() { delete inst_host; }
void TestHarness::_assign() {
    inst_host->data = _ASSIGN(saved);
    inst_host->_assign();
}
void TestHarness::_work(bool) {
    saved._next = reset() ? cpphdl::logic<8>(0) : inst_host->result();
    inst_host->_work(bool(reset()));
}
void TestHarness::_strobe() {
    saved.strobe();
    inst_host->_strobe();
}
