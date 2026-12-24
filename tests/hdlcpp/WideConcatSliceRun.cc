#include <cassert>
#include <cstdint>
#ifdef CONCAT_RTL
#include "VWideConcatSlice.h"
#else
#include "generated/WideConcatSlice.h"
long _system_clock = 0;
#endif

int main() {
#ifdef CONCAT_RTL
    VWideConcatSlice model;
#else
    WideConcatSlice<> model;
    cpphdl::logic<64> high, low;
    model.high_i_in = _ASSIGN(high);
    model.low_i_in = _ASSIGN(low);
    model._assign();
#endif
    for (unsigned bit = 0; bit < 128; ++bit) {
        const uint64_t mask = uint64_t{1} << (bit % 64);
        const uint64_t hi = bit >= 64 ? mask : ~mask;
        const uint64_t lo = ~hi;
#ifdef CONCAT_RTL
        model.high_i = hi;
        model.low_i = lo;
        model.eval();
        const uint64_t middle = model.middle_o, swapped = model.swapped_o;
#else
        high = hi;
        low = lo;
        ++_system_clock;
        const uint64_t middle = uint64_t(model.middle_o_out());
        const uint64_t swapped = uint64_t(model.swapped_o_out());
#endif
        assert(middle == ((hi << 27) | (lo >> 37)));
        assert(swapped == ((lo << 32) | (hi >> 32)));
    }
}
