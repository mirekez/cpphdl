#include "runtime.h"

#include <cpphdl.h>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <sys/mman.h>

namespace xiangshan {
namespace {

constexpr uint64_t ram_bytes = 128 * 1024 * 1024;
constexpr uint64_t ram_words = ram_bytes / sizeof(uint64_t);
struct Ram {
  uint64_t* data = nullptr;
  ~Ram() {
    if (data)
      munmap(data, ram_bytes);
  }
} ram;
struct Trap {
  bool valid = false;
  uint64_t code = 0;
  uint64_t pc = 0;
  uint64_t cycles = 0;
} trap;

} // namespace

void load_image(const char* path) {
  std::ifstream image(path, std::ios::binary | std::ios::ate);
  const auto size = image.tellg();
  if (size <= 0 || size > static_cast<std::streamoff>(ram_bytes))
    throw std::runtime_error("cannot load raw XiangShan image");
  void* storage = mmap(nullptr, ram_bytes, PROT_READ | PROT_WRITE,
                       MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
  if (storage == MAP_FAILED)
    throw std::runtime_error("cannot map XiangShan simulation RAM");
  ram.data = static_cast<uint64_t*>(storage);
  image.seekg(0);
  if (!image.read(static_cast<char*>(storage), size))
    throw std::runtime_error("cannot read XiangShan image");
}

uint64_t read_ram(uint64_t index) {
  return ram.data[index % ram_words];
}

void write_ram(uint64_t index, uint64_t data, uint64_t mask) {
  if (index >= ram_words)
    throw std::runtime_error("XiangShan RAM write is out of bounds");
  auto& word = ram.data[index];
  word = (word & ~mask) | (data & mask);
}

uint64_t read_flash(uint32_t address) {
  // The stock difftest flash trampoline jumps to 0x80000000.
  constexpr uint64_t flash[] = {0x01f292930010029b, 0x00028067};
  const auto word = address / sizeof(uint64_t);
  return word < 2 ? flash[word] : 0;
}

void report_trap(uint64_t code, uint64_t pc, uint64_t cycles) {
  trap = {true, code, pc, cycles};
}

void uart_byte(unsigned byte) {
  std::putchar(byte);
  if (byte == '\n')
    std::fflush(stdout);
}

int run(int argc, char** argv, void (*simulate)(uint64_t)) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s rocket64-mmul.bin\n", argv[0]);
    return 2;
  }
  uint64_t limit = 100000000;
  if (const auto* value = std::getenv("CPPHDL_MAX_CYCLES")) {
    const auto* end = value + std::strlen(value);
    const auto result = std::from_chars(value, end, limit);
    if (result.ec != std::errc{} || result.ptr != end || !limit) {
      std::fprintf(stderr, "CPPHDL_MAX_CYCLES must be a positive integer\n");
      return 2;
    }
  }
  try {
    load_image(argv[1]);
    for (unsigned reset = 0; reset < reset_cycles; ++reset)
      simulate(reset);
    const auto stop = limit > std::numeric_limits<uint64_t>::max() - reset_cycles
                          ? std::numeric_limits<uint64_t>::max()
                          : limit + reset_cycles;
    for (uint64_t cycle = reset_cycles; cycle < stop; ++cycle) {
      simulate(cycle);
      if (trap.valid) {
        std::printf("HIT %s TRAP at pc = 0x%llx\n",
                    trap.code ? "BAD" : "GOOD",
                    static_cast<unsigned long long>(trap.pc));
        std::printf("XiangShan target cycles: %llu\n",
                    static_cast<unsigned long long>(trap.cycles));
        return trap.code ? 1 : 0;
      }
    }
    std::fprintf(stderr, "XiangShan cycle limit reached\n");
    return 124;
  } catch (const cpphdl_exception& error) {
    std::fprintf(stderr, "C++HDL simulation failed: %s\n", error.text.c_str());
  } catch (const std::exception& error) {
    std::fprintf(stderr, "C++HDL simulation failed: %s\n", error.what());
  }
  return 2;
}

} // namespace xiangshan
