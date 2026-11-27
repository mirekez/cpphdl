#pragma once

#include <cstdint>

namespace xiangshan {

inline constexpr unsigned reset_cycles = 50;

void load_image(const char* path);
uint64_t read_ram(uint64_t index);
void write_ram(uint64_t index, uint64_t data, uint64_t mask);
uint64_t read_flash(uint32_t address);
void report_trap(uint64_t code, uint64_t pc, uint64_t cycles);
void uart_byte(unsigned byte);
int run(int argc, char** argv, void (*simulate)(uint64_t));

} // namespace xiangshan
