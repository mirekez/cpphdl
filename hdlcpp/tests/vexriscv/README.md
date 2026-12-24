# VexRiscv RV32I benchmark

Run from this directory with an RV32-capable bare-metal GCC/G++ and objcopy
on `PATH` or in `$RISCV_HOME/bin`. Set `CROSS_COMPILE` for a custom prefix.
The scripts use Git, Verilator 5, HDLCPP and a C++23 host compiler. They
prefer the repository's CMake test compiler when available; `CPPHDL_CXX`
overrides it.

```bash
./.compare.sh                         # 1, 2, 4, 8 threads
./.compare.sh --16_threads            # also 16
BENCH_THREADS=2 ./.compare.sh         # only 2
VEXRISCV_SHORT=1 ./.compare.sh --16_threads  # quick correctness check
```

The first build fetches the pinned LiteX VexRiscv Min Verilog into
`vexriscv/`. Both backends use the same Wishbone wrapper and the same
two-state tie-off for the unused compressed-instruction flag. HDLCPP
converts the Verilog directly to a C++HDL native graph. Neither FIRTool
nor Yosys is needed.

The default workload runs ten 32x32 integer matrix multiplies
(327,680 multiply-accumulates, checksum `0xd6d5c5c5`).
The short 4x4 workload (`0x48b4410d`) is for smoke tests,
not performance measurements. Each simulator checks the program output
and exit status. Comparisons also require identical cycle counts, bus
transaction counts and Wishbone trace hashes at every thread count.

The comparison rebuilds the simulators and prints the TSV report path.
For separate builds and runs, use the same environment settings throughout:

```bash
./.build_vexriscv.sh                  # prepare RTL and workload
./convert.sh                          # HDLCPP conversion only
./.build_all.sh --16_threads          # reuse verified builds
./.run_vexriscv_verilator-2threads.sh
./.run_vexriscv_cpphdl-native-graph-2threads.sh
```

The individual `.build_vexriscv_*` and `.run_vexriscv_*` scripts use no
suffix for one thread and `-2threads`, `-4threads`, `-8threads` or
`-16threads` otherwise. Set `BENCH_TEMPORAL=0` for within-cycle scheduling.
When there are fewer CPUs available than requested threads, the Verilator
build disables lock spinning. Use enough dedicated CPUs for timing runs.
