#ifdef SPLIT_OUTPUT
#include "ClockTop.h"
#include "Defaults.h"
#include "External.h"
#include "Multiply.h"
#include "Multiply3.h"
#include "ResetTop.h"
#include "WideConcat.h"
#else
#include "Emitter.h"
#endif

#include <cstdio>
#include <cstring>
#include <random>

long _system_clock = 0;
using cpphdl::logic;
using firtool_cpphdl::constant;
using firtool_cpphdl::multiply;

template<size_t Width>
static bool products(std::mt19937_64 &rng) {
    logic<Width> mask(0);
    for (size_t bit = 0; bit < Width; ++bit)
        mask.set(bit, 1);

    // Independent binary convolution, truncated modulo 2^Width.
    auto check = [](logic<Width> a, logic<Width> b) {
        unsigned carry = 0;
        logic<Width> expected(0);
        for (size_t bit = 0; bit < Width; ++bit) {
            for (size_t i = 0; i <= bit; ++i)
                carry += a.get(i) & b.get(bit - i);
            expected.set(bit, carry & 1);
            carry >>= 1;
        }
        if (multiply<Width>(a, b) == expected)
            return true;
        std::fprintf(stderr, "Incorrect %zu-bit product\n", Width);
        return false;
    };
    if (!check(0, mask) || !check(1, mask) || !check(mask, mask))
        return false;
    if constexpr (Width > 64) {
        logic<Width> high(0);
        high.set(Width - 1, 1);
        if (!check(1ULL << 63, 2) || !check(high, 1) || !check(UINT64_MAX, UINT64_MAX))
            return false;
    }
    for (unsigned i = 0; i < 80; ++i) {
        logic<Width> a(0), b(0);
        for (size_t bit = 0; bit < Width; ++bit) {
            auto bits = rng();
            a.set(bit, bits & 1);
            b.set(bit, (bits >> 1) & 1);
        }
        if (!check(a, b))
            return false;
    }
    return true;
}

template<size_t... Widths>
static bool checkSupport() {
    std::mt19937_64 rng(0x4d554c);
    if (!(products<Widths>(rng) && ...))
        return false;
    if (multiply<128>(UINT64_MAX, UINT64_MAX) != constant<128>({1, UINT64_MAX - 1}) ||
        multiply<65>(logic<8>(255), logic<64>(UINT64_MAX)) != constant<65>({UINT64_MAX - 254, 0}))
        return false;
    auto parity = constant<129>({1, 0, 1});
    if (cpphdl::reduce_xor(parity))
        return false;
    parity.set(64, 1);
    parity.bytes[16] |= 0xfe; // Padding must not contribute to parity.
    return cpphdl::reduce_xor(parity) != 0;
}

static bool checkMultiply() {
    logic<128> lhs(0), rhs(0), third(0);
    Multiply two;
    Multiply3 three;
    two.lhs = [&] { return lhs; };
    two.rhs = [&] { return rhs; };
    three.lhs = [&] { return lhs; };
    three.rhs = [&] { return rhs; };
    three.third = [&] { return third; };
    two._assign();
    three._assign();

    using UInt = unsigned __int128;
    auto value = [](UInt x) { return constant<128>({uint64_t(x), uint64_t(x >> 64)}); };
    auto matches = [&](auto &dut, UInt x) {
        int parity = __builtin_parityll(uint64_t(x)) ^ __builtin_parityll(uint64_t(x >> 64));
        return dut.result() == value(x) && dut.odd() == parity;
    };
    auto check = [&](UInt a, UInt b, UInt c) {
        lhs = value(a);
        rhs = value(b);
        third = value(c);
        ++_system_clock;
        return matches(two, a * b) && matches(three, a * b * c);
    };
    return check(0, ~UInt(0), 3) && check(UINT64_MAX, UINT64_MAX, 5) &&
           check((UInt(1) << 127) + 7, 17, 9);
}

static bool checkConcat() {
    WideConcat dut;
    dut.zero = [] { return logic<1>(0); };
    dut.one = [] { return logic<1>(1); };
    dut._assign();
    return dut.value() == constant<130>({0x8000000080000081ULL, 0x200000002ULL, 2});
}

static int checkClocks() {
    ClockTop dut;
    cpphdl::logic<1> clock = 1, jtag = 0, data = 1;
    dut.clock = [&] { return &clock; };
    dut.jtag = [&] { return &jtag; };
    dut.data = [&] { return &data; };
    dut._assign();
    auto step = [&] {
        ++_system_clock;
        dut._work(false);
        dut._strobe();
    };
    step();
    if (!dut.fabric_q() || dut.jtag_q())
        return 1;
    clock = 0;
    jtag = 1;
    step();
    if (!dut.jtag_q())
        return 2;
    data = 0;
    step();
    if (!dut.fabric_q() || dut.jtag_q())
        return 3;
    return 0;
}

static int checkReset() {
    ResetTop dut;
    cpphdl::logic<1> clock = 1, enable = 0, reset = 1, data = 0;
    dut.clock = [&] { return &clock; };
    dut.enable = [&] { return &enable; };
    dut.reset = [&] { return &reset; };
    dut.data = [&] { return &data; };
    dut._assign();
    auto step = [&] {
        ++_system_clock;
        dut._work(false);
        dut._strobe();
    };
    step();
    if (!dut.async_q() || dut.sync_q())
        return 1;
    reset = 0;
    step();
    if (!dut.async_q() || dut.sync_q())
        return 2;
    enable = 1;
    step();
    if (dut.async_q() || dut.sync_q())
        return 3;
    reset = 1;
    step();
    if (!dut.async_q() || !dut.sync_q())
        return 4;
    return 0;
}

static bool checkMetadata() {
    return External::cpphdl_parameter_CAPACITY == constant<128>({14083847773837265618ULL, 6692605942ULL}) &&
           !std::strcmp(External::cpphdl_external_name, "VendorRam") &&
           !std::strcmp(External::cpphdl_parameter_LABEL, "ram\"label") &&
           !std::strcmp(Defaults::cpphdl_external_name, "Defaults") &&
           Defaults::cpphdl_parameter_COUNT == constant<17>({131070}) &&
           !std::strcmp(Defaults::cpphdl_parameter_LABEL, "default");
}

int main() {
    if (!checkSupport<1, 8, 31, 32, 63, 64, 65, 96, 127, 128, 129, 256, 512>())
        return std::fprintf(stderr, "Support arithmetic or parity failed\n"), 1;
    if (!checkMultiply())
        return std::fprintf(stderr, "Binary or ternary multiply failed\n"), 1;
    if (!checkConcat())
        return std::fprintf(stderr, "Wide concat failed\n"), 1;
    if (int step = checkClocks())
        return std::fprintf(stderr, "Mixed clock step %d failed\n", step), 1;
    if (int step = checkReset())
        return std::fprintf(stderr, "Reset step %d failed\n", step), 1;
    if (!checkMetadata())
        return std::fprintf(stderr, "External parameters failed\n"), 1;
    std::puts("PASS: 1102 products, parity, concat, clocks, resets and external parameters");
}
