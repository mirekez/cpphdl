#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef BENCH_BLOCK_THREADS
#include <cpphdl_graph_temporal.h>
#endif

// Partition external RAM into validation units. Even a partial write
// depends on the old unit, so validate writes as well as reads.
template<class Word, size_t Size>
struct BenchRam {
    std::array<Word, Size> data{};
#ifdef BENCH_BLOCK_THREADS
    static constexpr size_t unit = 16 / sizeof(Word);
    static_assert(sizeof(Word) <= 64 && Size % unit == 0);
    std::array<Word, Size> before{};
    std::array<bool, Size / unit> touched{};
    void start(const BenchRam& source) { before = data = source.data; }
    bool valid(const BenchRam& source) const {
        for (size_t i = 0; i < touched.size(); ++i)
            if (touched[i] && std::memcmp(&before[i*unit], &source.data[i*unit], unit*sizeof(Word))) return false;
        return true;
    }
    void publish(BenchRam& target) const {
        for (size_t i = 0; i < touched.size(); ++i)
            if (touched[i]) std::memcpy(&target.data[i*unit], &data[i*unit], unit*sizeof(Word));
    }
#endif
    Word& operator[](size_t address) {
#ifdef BENCH_BLOCK_THREADS
        touched[address / unit] = true;
#endif
        return data[address];
    }
};

struct BenchCpu {
    BenchRam<uint8_t, 0x20000> ram;
    uint64_t digest = 14695981039346656037ull;
    uint64_t commits = 0, fetches = 0, reads = 0, writes = 0;
    std::string console;
    bool passed = false;
#ifdef BENCH_BLOCK_THREADS
    bool buffer = false;
    std::vector<uint32_t> trace;
    void start(const BenchCpu& source) {
        ram.start(source.ram);
        buffer = true;
    }
    bool valid(const BenchCpu& source) const { return ram.valid(source.ram); }
    void publish(BenchCpu& target) const {
        ram.publish(target.ram);
        for (auto word : trace) target.hash(word);
        target.commits += commits;
        target.fetches += fetches;
        target.reads += reads;
        target.writes += writes;
        target.console += console;
        target.passed = passed;
    }
#endif
    void hash(uint32_t word) {
#ifdef BENCH_BLOCK_THREADS
        if (buffer) { trace.push_back(word); return; }
#endif
        digest = (digest ^ word) * 1099511628211ull;
    }
    template<class Word>
    static void check(uint32_t address) {
        if (address > 0x20000 - sizeof(Word) || address % sizeof(Word))
            throw std::runtime_error("invalid RAM address");
    }
    template<class Word = uint32_t>
    Word load(uint32_t address) {
        check<Word>(address);
        Word value = 0;
        for (unsigned i = 0; i < sizeof(Word); ++i) value |= Word(ram[address+i]) << (8*i);
        return value;
    }
    template<class Word>
    void store(uint32_t address, unsigned mask, Word data) {
        check<Word>(address);
        for (unsigned i = 0; i < sizeof(Word); ++i)
            if (mask & (1u << i)) ram[address+i] = uint8_t(data >> (8*i));
    }
};

template<class Host, class Cycle, class Marker>
unsigned runCycles(Dut& dut, Host& host, unsigned limit, Cycle cycle, Marker marker) {
#ifdef BENCH_BLOCK_THREADS
    cpphdl::graph_runtime::TemporalStats stats;
    const auto cycles = cpphdl::graph_runtime::runTemporal(dut, host, limit, BENCH_BLOCK_THREADS, cycle, marker, stats);
    fprintf(stderr, "Temporal: %llu/%llu speculative blocks accepted, %llu cycles\n",
            (unsigned long long)stats.accepted, (unsigned long long)stats.attempts,
            (unsigned long long)stats.parallelCycles);
    return cycles;
#else
    for (unsigned i = 0; i < limit; ++i)
        if (cycle(dut, host, i+1)) return i+1;
    return 0;
#endif
}
