#include "HostTop.h"
#include "Host.h"
HostTop::HostTop() { inst_host = new Host(); }
HostTop::~HostTop() { delete inst_host; }
void HostTop::_assign() {
    inst_host->data = _ASSIGN(data());
    inst_host->enable = _ASSIGN(enable());
    inst_host->_assign();
    result = _ASSIGN(cpphdl::cat<8, 8>(saved, inst_host->result()));
}
void HostTop::_work(bool) {
    saved._next = inst_host->result() ^ data();
    if (enable())
        inst_host->_work(bool(reset()));
}
void HostTop::_strobe() {
    saved.strobe();
    inst_host->_strobe();
}
