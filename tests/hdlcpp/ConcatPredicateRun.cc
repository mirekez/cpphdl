#include <cassert>
#include <cstdint>
#include "generated/ConcatPredicate.h"
long _system_clock = 0;

int main() {
    ConcatPredicate<> model;
    cpphdl::logic<4> left, right;
    model.a_i_in = _ASSIGN(left);
    model.b_i_in = _ASSIGN(right);
    model._assign();
    for (unsigned a = 0; a < 16; ++a) {
        for (unsigned b = 0; b < 16; ++b) {
            left = a;
            right = b;
            ++_system_clock;
            const unsigned expected = ((a == b) << 7) | ((a < b) << 6) |
                                      ((a == 0) << 5) | ((b == 15) << 4) | (a ^ b);
            assert(uint64_t(model.flags_o_out()) == expected);
        }
    }
}
