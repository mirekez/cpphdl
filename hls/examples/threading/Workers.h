// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../Thread.h"
#include "../llm/Transformer.h"
#include "../../../lib/math/Q48Math.h"

namespace threaded_llm {
using C = integer_llm::SmallModel;
using L = integer_llm::Layout<C>;
using integer_llm::Q;
using integer_llm::Wide;
using integer_llm::UWide;
using integer_llm::multiply;
using Math = cpphdl_examples::math::Q48Math;
using Bank = cpphdl::hls::external_ptr<Q>;

static_assert(C::layers == 1 && C::head == 2 && C::dim == 4);
constexpr unsigned second_bank = L::words * sizeof(Q);
constexpr unsigned logits = L::words;
constexpr unsigned bank_words = logits + C::context * C::vocab;

// Keep the same word offsets as the reference inside each private bank.
inline Q dot(Bank w, const Q* x, unsigned count) {
    UWide sum = 0;
    for (unsigned i = 0; i < count; ++i)
        sum = integer_llm::accum(sum, w[i], x[i]);
    return Q(Wide(sum) >> 48);
}

inline void normalize(Q* y, const Q* x, Bank gamma) {
    Wide sum = 0;
    for (unsigned i = 0; i < C::dim; ++i) sum += Wide(x[i]) * x[i];
    Q scale = Math::inverse_sqrt(Q((sum >> 48) / C::dim) + 281474976);
    for (unsigned i = 0; i < C::dim; ++i)
        y[i] = multiply(multiply(x[i], scale), gamma[i]);
}

inline void rotate(Q* pair, Q cosine, Q sine) {
    Q a = pair[0], b = pair[1];
    pair[0] = multiply(a, cosine) - multiply(b, sine);
    pair[1] = multiply(b, cosine) + multiply(a, sine);
}

// One call per activation word. Word zero computes the whole attention
// residual once. Subsequent calls serialize the saved row into the link.
struct Attention {
    Q keys[C::context * C::kvdim]{}, values[C::context * C::kvdim]{};
    Q hidden[C::dim]{};

    uint64_t command(uint32_t token, uint32_t position, uint32_t word) {
        if (word != 0) return uint64_t(hidden[word]);
        auto bank = cpphdl::hls::external_memory<Q>(0);
        auto w = bank + L::layer_start;
        Q x[C::dim], query[C::dim], attended[C::dim], scores[C::context];
        for (unsigned i = 0; i < C::dim; ++i)
            hidden[i] = bank[L::embedding + token * C::dim + i];
        normalize(x, hidden, w + L::in);
        Q cosine = bank[L::rope + position * C::head];
        Q sine = bank[L::rope + position * C::head + 1];
        for (unsigned i = 0; i < C::dim; ++i)
            query[i] = dot(w + L::q + i*C::dim, x, C::dim) + w[L::qb+i];
        unsigned slot = position * C::kvdim;
        for (unsigned i = 0; i < C::kvdim; ++i) {
            keys[slot+i] = dot(w + L::k + i*C::dim, x, C::dim) + w[L::kb+i];
            values[slot+i] = dot(w + L::v + i*C::dim, x, C::dim) + w[L::vb+i];
        }
        for (unsigned h = 0; h < C::kvheads; ++h)
            rotate(keys + slot + h*C::head, cosine, sine);
        Q scale = Math::inverse_sqrt(Q(C::head) * integer_llm::one);
        for (unsigned h = 0; h < C::heads; ++h) {
            unsigned q = h*C::head;
            unsigned kv = (h / (C::heads / C::kvheads)) * C::head;
            rotate(query + q, cosine, sine);
            Q maximum = INT64_MIN;
            for (unsigned t = 0; t <= position; ++t) {
                Wide product = 0;
                for (unsigned d = 0; d < C::head; ++d)
                    product += Wide(query[q+d]) * keys[t*C::kvdim + kv+d];
                scores[t] = multiply(Q(product >> 48), scale);
                if (scores[t] > maximum) maximum = scores[t];
            }
            Q sum = 0;
            for (unsigned t = 0; t <= position; ++t) {
                scores[t] = Math::exp_negative(scores[t] - maximum);
                sum += scores[t];
            }
            for (unsigned d = 0; d < C::head; ++d) attended[q+d] = 0;
            for (unsigned t = 0; t <= position; ++t) {
                Q probability = Math::divide(scores[t], sum);
                for (unsigned d = 0; d < C::head; ++d)
                    attended[q+d] += multiply(probability, values[t*C::kvdim + kv+d]);
            }
        }
        for (unsigned i = 0; i < C::dim; ++i)
            hidden[i] += dot(w + L::o + i*C::dim, attended, C::dim);
        return uint64_t(hidden[0]);
    }
};

struct FeedForward {
    Q hidden[C::dim]{};

    // The first three commands acknowledge receipt with zero. The last
    // commits all logits to bank 1 before returning the winning ID plus one.
    uint64_t command(uint32_t low, uint32_t high, uint32_t index) {
        unsigned word = index % C::dim;
        hidden[word] = Q((uint64_t(high) << 32) | low);
        if (word + 1 != C::dim) return 0;
        auto bank = cpphdl::hls::external_memory<Q>(second_bank);
        auto w = bank + L::layer_start;
        Q x[C::dim], activation[C::inter];
        normalize(x, hidden, w + L::post);
        for (unsigned i = 0; i < C::inter; ++i) {
            Q gate = dot(w + L::gate + i*C::dim, x, C::dim);
            Q up = dot(w + L::up + i*C::dim, x, C::dim);
            activation[i] = multiply(Math::silu(gate), up);
        }
        for (unsigned i = 0; i < C::dim; ++i)
            hidden[i] += dot(w + L::down + i*C::inter, activation, C::inter);
        normalize(x, hidden, bank + L::final_norm);
        Q best = INT64_MIN;
        unsigned winner = 0;
        for (unsigned i = 0; i < C::vocab; ++i) {
            Q value = dot(bank + L::embedding + i*C::dim, x, C::dim);
            bank[logits + (index / C::dim)*C::vocab + i] = value;
            if (value > best) {
                winner = i;
                best = value;
            }
        }
        return winner + 1;
    }
};
}
