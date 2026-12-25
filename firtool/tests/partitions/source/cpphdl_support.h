#pragma once
#include <cpphdl.h>
namespace firtool_cpphdl {
template <size_t W, size_t N, class I>
cpphdl::logic<W> array_get(const cpphdl::logic<W * N>& data, const I& index) {
    cpphdl::logic<W> result = 0;
    size_t first = static_cast<uint64_t>(index) * W;
    for (size_t bit = 0; bit < W; ++bit)
        if (first + bit < W * N)
            result.set(bit, data.get(first + bit));
    return result;
}
}
