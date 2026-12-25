#include "Leaf.h"
void Leaf::_assign() {
    result = _ASSIGN((saved ^ firtool_cpphdl::array_get<8, 4>(rom, data().slice<1, 0>())));
}
void Leaf::_work(bool reset) {
    auto address = uint64_t(data()) % 4;
    saved._next = reset ? cpphdl::logic<8>(0) : cpphdl::logic<8>(memory[address]);
    memory[address] = data();
}
void Leaf::_strobe() {
    saved.strobe();
    memory.apply();
}
