#include "model.h"
#include <array>
#include <cstdint>
#include <cstdio>

static uint64_t randomState = 0x156847abcdull;
static uint32_t randomWord() {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 7;
    randomState ^= randomState << 17;
    return uint32_t(randomState);
}
static uint32_t transform(uint32_t value) {
    return ((value << 24) | (value >> 8)) ^ 0x5a00u;
}
static uint32_t part(uint32_t value, int start, int extent) {
    uint32_t result = 0;
    for (int lane = 0; lane < 8; ++lane) {
        const int bit = start + lane;
        if (bit >= 0 && bit < extent) result |= ((value >> bit) & 1u) << lane;
    }
    return result;
}

int main() {
    cpphdl_native::Model model;
    std::array<uint32_t, 5> bank{};
    std::array<std::array<uint8_t, 2>, 2> nested{};
    std::array<std::array<uint32_t, 3>, 4> dualMemory{};
    std::array<uint32_t, 3> dualOld{};
    uint32_t counter = 0;
    bool previousClock = false, previousClockB = false, previousReset = true;
    for (unsigned sample = 0; sample < 20000; ++sample) {
        const bool clock = randomWord() & 1;
        const bool reset = sample > 0 && (randomWord() % 11) != 0;
        const bool enable = randomWord() & 1;
        const unsigned index = randomWord() % 8;
        const unsigned mode = randomWord() % 4;
        const unsigned shift = randomWord() % 128;
        std::array<uint32_t, 5> inputs;
        for (auto& word : inputs) word = randomWord();
        const bool clockB = inputs[3] & 1;
        model.clk[0] = clock;
        model.clk_b[0] = clockB;
        model.reset_n[0] = reset;
        model.enable[0] = enable;
        model.index[0] = index;
        model.mode[0] = mode;
        model.shift[0] = shift;
        model.inputs = inputs;
        const unsigned ramIndex = index & 3;
        auto& row = dualMemory[ramIndex];
        if (!previousClock && clock) {
            dualOld = row;
            if (ramIndex < 3) for (unsigned lane = 0; lane < 2; ++lane)
                if (inputs[4] & (1u << lane)) row[lane] = (row[lane] & 0xffff0000u) | (inputs[lane] & 0xffffu);
        }
        if (!previousClockB && clockB && ramIndex < 3) {
            for (unsigned lane = 0; lane < 2; ++lane)
                if (inputs[4] & (4u << lane)) row[lane] = (row[lane] & 0xffffu) | (inputs[lane] & 0xffff0000u);
            if (inputs[4] & 16u) row[2] = inputs[2] & 0xffffu;
        }
        previousClockB = clockB;
        if ((!previousClock && clock) || (previousReset && !reset)) {
            if (!reset) {
                counter = 0xfffffff0u;
                for (unsigned lane = 0; lane < 5; ++lane) bank[lane] = 0x89abcdefu + lane;
                nested = {{{0x12, 0x34}, {0x56, 0x78}}};
            } else if (enable) {
                ++counter;
                for (unsigned lane = 0; lane < 2; ++lane) nested[lane][index & 1] = uint8_t(inputs[lane]);
                if (index < 5)
                    bank[index] = (transform(inputs[index]) & 0xffff0000u) |
                                  ((inputs[index] & 255u) << 8) | (bank[index] >> 24);
            }
        }
        previousClock = clock;
        previousReset = reset;
        const uint32_t selected = index < 5 ? inputs[index] : 0;
        uint32_t mixed = mode == 0 ? transform(selected) : mode == 1 ? selected ^ 0x01234567u :
                         mode == 2 ? (enable ? selected + 9u : selected - 11u) : 0;
        for (unsigned offset = 0; offset < 4; ++offset)
            mixed = (mixed & ~(7u << (offset * 8))) | (((selected >> (offset * 3)) & 7u) << (offset * 8));
        int32_t amount = int32_t((selected >> 16) & 511u);
        if (amount & 256) amount -= 512;
        const uint32_t shifted = uint32_t(amount >> (shift < 32 ? shift : 31)) & 511u;
        const uint32_t extended = (selected & 15u) | ((selected & 8u) ? 4080u : 0u);
        uint32_t reversed = 0;
        for (unsigned bit = 0; bit < 4; ++bit) reversed |= ((selected >> bit) & 1u) << (3-bit);
        const uint32_t unpacked = index >= 2 && index <= 6 ? inputs[index-2] & 255u : 0;
        uint32_t equal = 0;
        for (unsigned lane = 0; lane < 5; ++lane) equal |= uint32_t(bank[lane] == inputs[lane]) << lane;
        model.step();
        if (model.dual_word != row || model.dual_old != dualOld) {
            std::fprintf(stderr, "native graph masked dual-port RAM mismatch sample=%u\n", sample);
            return 1;
        }
        const uint32_t swapped = ((selected & 0xffu) << 24) | ((selected & 0xff00u) << 8) |
                                 ((selected >> 8) & 0xff00u) | (selected >> 24);
        const uint32_t padded = ((selected & 0xfu) << 12) | ((selected & 0xf0u) << 4) |
                                ((selected & 0x300u) >> 2);
        const uint32_t nestedStream = ((selected & 0xfu) << 8) | (selected & 0xf0u) |
                                      ((selected >> 8) & 0xfu);
        if (model.stream_bytes[0] != swapped || model.stream_padded[0] != padded ||
            model.stream_nested[0] != nestedStream) {
            std::fprintf(stderr, "native graph streaming concatenation mismatch sample=%u\n", sample);
            return 1;
        }
        const bool matchesLowBits = (index & 3u) == 1 || (index & 3u) == 2;
        if (model.case_z[0] != (matchesLowBits ? 1u : index == 4 ? 2u : 0u) ||
            model.case_x[0] != (index & 4u ? 3u : matchesLowBits ? 1u : 0u)) {
            std::fprintf(stderr, "native graph wildcard case mismatch sample=%u\n", sample);
            return 1;
        }
        if (model.nested_word[0] != nested[(index >> 1) & 1][index & 1] || model.held_word[0] != 0 ||
            model.included[0] != ((index & 5) == 1 || index == 6)) {
            std::fprintf(stderr, "native graph aggregate or inside mismatch sample=%u\n", sample);
            return 1;
        }
        const int partBase = int(shift & 15) - int(shift & 16);
        unsigned zeroes = 0;
        while (zeroes < 8 && ((selected >> zeroes) & 1u) == 0) ++zeroes;
        if (model.indexed_up[0] != part(selected, partBase, 32) ||
            model.indexed_down[0] != part(selected, 15 - partBase, 16) ||
            model.partial_word[0] != ((selected & 15u) << 3) || model.trailing_zeroes[0] != zeroes) {
            std::fprintf(stderr, "native graph indexed part-select or counted-loop mismatch sample=%u\n", sample);
            return 1;
        }
        if (model.bank_out != bank || model.count_out[0] != counter || model.selected_out[0] != selected ||
            model.mixed_out[0] != mixed || model.shifted[0] != shifted || model.equal_flags[0] != equal ||
            model.extended[0] != extended || model.reversed[0] != reversed || model.unpacked_select[0] != unpacked) {
            std::fprintf(stderr, "native graph mismatch sample=%u selected=%08x/%08x mixed=%08x/%08x shift=%x/%x count=%x/%x\n",
                         sample,model.selected_out[0],selected,model.mixed_out[0],mixed,model.shifted[0],shifted,model.count_out[0],counter);
            return 1;
        }
    }
    std::puts("native graph: 20000 randomized event/reset/field/NBA samples passed");
}
