#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <utility>
#include <vector>

namespace cpphdl::graph_runtime {

struct TemporalStats {
    uint64_t attempts = 0, accepted = 0, parallelCycles = 0;
};

namespace temporal {
using Snapshot = std::vector<uint64_t>;

template <class Model> Snapshot save(Model& model) {
    Snapshot state;
    model.__cpphdl_visit_state([&](auto& word, unsigned) { state.push_back(word); });
    return state;
}

template <class Model> void restore(Model& model, const Snapshot& state) {
    size_t index = 0;
    model.__cpphdl_visit_state([&](auto& word, unsigned) { word = state[index++]; });
    model.__cpphdl_invalidate_state();
    model.__cpphdl_invalidate_memories();
}

// A counter can be split into neighboring words, with the high word
// incremented only on carry. Infer its increment from a pair of intervals
// with different carry counts. This is a prediction, never a validation rule.
struct Predictor {
    std::vector<unsigned> widths;
    Snapshot increments;

    template <class Model> void initialize(Model& model) {
        if (!widths.empty()) return;
        model.__cpphdl_visit_state([&](auto&, unsigned width) { widths.push_back(width); });
        increments.resize(widths.size());
    }

    Snapshot predict(const Snapshot& older, const Snapshot& previous, const Snapshot& current, unsigned distance) {
        Snapshot result(current);
        for (size_t index = 0; index < current.size(); ++index) {
            const auto mask = ~uint64_t(0) >> (64 - widths[index]);
            // Alternate the last two strides. This also covers a constant stride.
            const auto pair = current[index] - older[index];
            const auto step = previous[index] - older[index];
            result[index] = (current[index] + (distance / 2) * pair + (distance % 2) * step) & mask;
            if (index + 1 == current.size()) continue;
            const size_t low = index + 1;
            const auto lowMask = ~uint64_t(0) >> (64 - widths[low]);
            const auto stride = (current[low] - previous[low]) & lowMask;
            if (!stride || stride != ((previous[low] - older[low]) & lowMask)) continue;

            const auto last = current[index] - previous[index];
            const bool firstCarry = previous[low] < older[low];
            const bool lastCarry = current[low] < previous[low];
            auto& increment = increments[index];
            if (firstCarry != lastCarry) {
                const auto larger = lastCarry ? last : step;
                const auto smaller = lastCarry ? step : last;
                increment = larger > smaller ? larger - smaller : 0;
            }
            if (!increment || step % increment || last % increment) continue;
            const auto base = last - lastCarry * increment;
            if (step != base + firstCarry * increment) continue;
            // Count carries without overflowing even when the low word is 64 bits.
            auto value = current[low];
            auto high = current[index] + distance * base;
            for (unsigned i = 0; i < distance; ++i) {
                value = (value + stride) & lowMask;
                if (value < stride) high += increment;
            }
            result[index] = high & mask;
        }
        return result;
    }
};
} // namespace temporal

// Cycle(model, host, absoluteCycle) must be deterministic, with all effects
// confined to its arguments. Return true to stop. Marker returns an optional
// key for detecting repetition; collisions affect prediction, not correctness.
// A fresh Host starts with start(source), validates all external dependencies
// with valid(current), and publishes buffered effects with publish(current).
template <class Model, class Host, class Cycle, class Marker>
unsigned runTemporal(Model& model, Host& host, unsigned limit, unsigned workers, const Cycle& cycle,
                     const Marker& marker, TemporalStats& stats) {
    using namespace temporal;
    // Small inner loops cannot amortize snapshot and thread startup costs.
    // Track both individual markers and the start of a burst of the same key.
    constexpr unsigned minEvents = 1024;
    struct History {
        unsigned last = 0, gap = 0, events = 0;
    };
    struct Entry {
        History single, burst;
    };
    std::vector<Entry> history(4096);
    unsigned time = 0, period = 0, next = 0, events = 0;
    uint64_t phaseKey = 0, learnedKey = 0;
    unsigned learnedPeriod = 0;
    Predictor predictor;
    Snapshot older, previous;
    while (time < limit) {
        if (cycle(model, host, ++time)) return time;
        if (!period || time < next) {
            auto key = marker(model);
            if (!key) continue;
            auto& entry = history[*key % history.size()];
            ++events;
            auto observe = [&](History& h) {
                const auto gap = time - h.last;
                const bool repeated = h.last && gap == h.gap && events - h.events >= minEvents;
                h = {time, gap, events};
                return repeated ? gap : 0u;
            };
            const bool newBurst = !entry.single.last || events - entry.single.events >= minEvents;
            const auto burst = newBurst ? observe(entry.burst) : 0;
            auto gap = std::max(observe(entry.single), burst);
            // Reuse a productive marker once, but always learn fresh state
            // strides. The interval may recur with completely different data.
            if (!period && newBurst && learnedPeriod && *key == learnedKey)
                gap = std::exchange(learnedPeriod, 0u);
            if (gap / 2 <= period || gap > (limit - time) / 3) continue;
            period = gap;
            phaseKey = *key;
            next = time + period;
            previous.clear();
            older = save(model);
            continue;
        }
        auto current = save(model);
        if (previous.empty()) {
            previous = std::move(current);
            next += period;
            continue;
        }

        // All workers start with the same external RAM. A later block
        // must validate its read set against earlier committed writes.
        const auto accepted = stats.accepted;
        predictor.initialize(model);
        unsigned retries = 0;
        while (true) {
            const unsigned count = std::min(workers, (limit - time) / period);
            if (count < 2) break;
            struct Block {
                Model dut;
                Host local;
                Snapshot start;
                unsigned cycles = 0;
                bool done = false;
                std::future<void> task;
            };
            std::vector<Block> blocks(count);
            auto execute = [&](Block& block, unsigned first) {
                restore(block.dut, block.start);
                while (block.cycles < period && !block.done)
                    block.done = cycle(block.dut, block.local, first + ++block.cycles);
            };
            for (unsigned i = 0; i < count; ++i) {
                auto& block = blocks[i];
                block.local.start(host);
                block.start = i ? predictor.predict(older, previous, current, i) : current;
                if (i) block.task = std::async(std::launch::async, execute, std::ref(block), time + i * period);
            }
            execute(blocks[0], time);
            unsigned used = 0;
            stats.attempts += count - 1;
            for (auto& block : blocks) {
                if (used) {
                    if (current != block.start) break;
                    block.task.wait();
                    if (!block.local.valid(host)) break;
                    // Exceptions from rejected futures are discarded with them.
                    block.task.get();
                }
                block.local.publish(host);
                time += block.cycles;
                older = std::move(previous);
                previous = std::move(current);
                current = save(block.dut);
                if (used) {
                    ++stats.accepted;
                    stats.parallelCycles += block.cycles;
                }
                ++used;
                if (block.done) {
                    restore(model, current);
                    return time;
                }
            }
            restore(model, current);
            if (used != count) {
                // Discard the entire invalid suffix. For a small state miss
                // retry from the committed boundary with updated strides.
                // Host conflicts and large phase changes end speculation.
                const auto& rejected = blocks[used].start;
                unsigned differences = 0;
                for (size_t i = 0; i < current.size() && differences <= 16; ++i)
                    differences += current[i] != rejected[i];
                if (!differences || differences > 16 || ++retries > 3) break;
            }
        }
        // Failed short-loop predictions must not erase a longer pattern.
        if (stats.accepted != accepted) {
            learnedPeriod = period;
            learnedKey = phaseKey;
            std::fill(history.begin(), history.end(), Entry{});
        }
        period = 0;
    }
    return 0;
}
} // namespace cpphdl::graph_runtime
