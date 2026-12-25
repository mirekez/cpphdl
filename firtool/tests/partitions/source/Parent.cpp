#include "Parent.h"
#include "Leaf.h"
Parent::Parent() {
    inst_left = new Leaf();
    inst_right = new Leaf();
}
Parent::~Parent() {
    delete inst_left;
    delete inst_right;
}
#ifdef PARTITION_REFERENCE_TEST
void Parent::initialize() {
    inst_left->initialize();
    inst_right->initialize();
}
#endif
void Parent::_assign() {
    inst_left->data = _ASSIGN(data());
    inst_right->data = _ASSIGN(cpphdl::logic<8>(uint64_t(data()) ^ uint64_t(inst_left->result())));
    inst_left->_assign();
    inst_right->_assign();
    result = _ASSIGN(cpphdl::cat<8, 8>(inst_left->result(), inst_right->result()));
}
void Parent::_work(bool) {
    if (enable().get(0))
        inst_left->_work(bool(reset()));
    if (enable().get(1))
        inst_right->_work(bool(reset()));
}
void Parent::_strobe() {
    inst_left->_strobe();
    inst_right->_strobe();
}
