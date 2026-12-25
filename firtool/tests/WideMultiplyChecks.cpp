#include "WideMultiply.cpp"
#include <cpphdl_graph_ports.h>
#include <cassert>
#include <cstdio>
#ifdef CHECK_NATIVE
#include "model.h"
#endif
long _system_clock = 0;
using U128 = __uint128_t;
template <size_t Width> cpphdl::logic<Width> bits(U128 value) {
    cpphdl::logic<Width> result = 0;
    for (unsigned i = 0; i < Width; ++i)
        result.set(i, (value >> i) & 1);
    return result;
}
template <size_t Width> U128 number(const cpphdl::logic<Width>& value) {
    U128 result = 0;
    for (unsigned i = 0; i < Width; ++i)
        result |= U128(value.get(i)) << i;
    return result;
}
int main() {
    WideMultiply dut;
    cpphdl::logic<108> lhs = 0, rhs = 0;
    dut.lhs = _ASSIGN_REG(lhs);
    dut.rhs = _ASSIGN_REG(rhs);
    dut._assign();
#ifdef CHECK_NATIVE
    cpphdl_native::Model graph;
#endif
    uint64_t state = 0x243f6a8885a308d3ULL;
    auto random = [&]() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    };
    const U128 mask = (U128(1) << 108) - 1;
    for (unsigned i = 0; i < 1000; ++i) {
        const U128 a = i == 0 ? U128(10) << 32 : (U128(random()) << 64 | random()) & mask;
        const U128 b = i == 0 ? U128(0xcccccccd) << 32 : (U128(random()) << 64 | random()) & mask;
        lhs = bits<108>(a);
        rhs = bits<108>(b);
        ++_system_clock;
        assert(number(dut.product()) == (a * b & mask));
        assert(number(firtool_cpphdl::multiply<73>(bits<73>(a), bits<73>(b))) ==
               (a * b & ((U128(1) << 73) - 1)));
#ifdef CHECK_NATIVE
        cpphdl::graph_runtime::pack(graph.lhs, lhs);
        cpphdl::graph_runtime::pack(graph.rhs, rhs);
        graph.eval(false);
        cpphdl::logic<108> result;
        cpphdl::graph_runtime::unpack(result, graph.product);
        assert(number(result) == (a * b & mask));
#endif
    }
    puts("Wide multiplication: 73/108-bit carries and 1000 randomized products PASSED");
}
