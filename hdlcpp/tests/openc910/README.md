# OpenC910 conversion and execution comparison

This benchmark compares native C++HDL graph simulation with Verilator on the
same OpenC910 integer matrix multiplication workload. `.compare.sh` reports
validated timings for one, four, and eight simulation threads, in that order.
It measures speedup against Verilator at the same thread count.

The source is [XUANTIE-RV/openc910](https://github.com/XUANTIE-RV/openc910), pinned
to `b91c90914c19f114d35c8f6b73408eb241ed847c`. The upstream `smart_run` SoC holds
hart 1 in reset. The RTL contains two cores, and one runs the workload in both
flows.

The workload is the shared `../cva6/matrix_multiply_large.cpp`, compiled for
RV64 with `MATRIX_SIZE=32` and `MATRIX_REPEATS=5`. Every simulator loads the same
image. A successful run prints the expected checksum.

```
CVA6_MMUL size=32 repeats=5 macs=163840 checksum=0xe33a45c5
```

Build `cpphdl` and set up the repository's pinned Slang checkout before running
the benchmark. Conversion builds `hdlcpp` from this checkout in the benchmark's
work directory. Set `HDLCPP` to select a prebuilt converter.
[Repository build instructions](../../../README.md#enable-hdlcpp-build)

On Linux, the benchmark uses Git, Bash 5, CMake 3.28 or newer, GNU make, GNU awk,
coreutils, util-linux
(`flock`, `taskset`, `setsid`), Verilator 5, and an RV64-capable GNU toolchain
with GCC, G++ and objcopy. Use a host Clang with static C++, GCC, and atomic
runtime libraries. Match the Clang libraries linked into `cpphdl` so it can
load the native frontend's precompiled headers.

Run the benchmark from this directory.

```bash
./.build_openc910.sh
./.compare.sh
```

The preparation script clones the pinned upstream source into `./openc910`
and builds the bare-metal image. `.compare.sh` refreshes the image when the
workload source changes, converts the RTL with HDLCPP, and builds and runs one
Verilator and one native graph simulator for each thread count. The results are
saved to `build/comparison.tsv`. Individual
`.build_*` and `.run_*` scripts can also run each stage, including the separate
default C++HDL and optimize-combs backends. For individual runs, establish the
validation trace with `.run_openc910_verilator.sh` first and run
`.build_openc910_hdlcpp.sh` before building the C++HDL models.

Run `./.compare.sh --8threads` for only the eight-thread pair. It prepares the
workload as needed, saves `build/comparison-8threads.tsv`, and uses the eight-thread
Verilator retirement trace for validation. The separate `-8threads` build and
run scripts use the same reference.

Native graph builds use delta memoization to skip chunks whose dependencies
stay unchanged. The multithreaded models track RAM writes and invalidate cached
reads when RAM contents change. Its partitioner gives hart 1 a lower weight
because the benchmark holds it in reset.
Use `OPENC910_MEMOIZE_DELTAS=0 ./.compare.sh` for uncached baseline timings.
To rebuild and measure only the one-thread native model
using an existing validated Verilator reference, run
`./.build_openc910_cpphdl-native-graph.sh` followed by
`./.run_openc910_cpphdl-native-graph.sh`.

Builds, generated sources, binaries and logs go to `./build` by default. Set
`OPENC910_WORK_ROOT` to put them on another filesystem. The scripts monitor
process-group resident memory and writable space, including the current user's
tmpfs quota when available. Set `OPENC910_JOBS` to control parallel compilation
and conversion jobs (default two). HDLCPP publishes metadata for each completed
level before converting parent modules. Verilator intermediates are removed
after successful validation.

Native lowering uses a precompiled-header cache assembled one dependency level
at a time, then releases it after serializing the hardware graph. This bounds
Clang's parsing memory and frees temporary space for native compilation. All
thread counts share the checked hardware graph and use C++HDL's standard emitter
to generate their respective schedules. The multithreaded builds enable
`FIX_SYNCHRO_STALLING_LOCK` for the native executor's libstdc++ wakeup workaround.
The first native build includes header
preparation and frontend lowering in its build time; later native builds reuse
the graph if the converter output, model wrapper, compilers and library headers
are unchanged. Delete `stamps/native-frontend` to force a fresh native frontend
measurement. All caches can be deleted with the rest of the work root.

The scripts discover `cpphdl` in the repository's build directories or on
`PATH`. For a checkout without the pinned Slang sources, they can also discover
a prebuilt `hdlcpp` in those locations. They prefer the repository's Conda Clang
when present and look for Verilator on `PATH` or in that Conda environment. The RISC-V toolchain search
checks `PATH` for `riscv64-unknown-elf-`, `riscv64-linux-gnu-` and
`riscv32-unknown-elf-`, then checks `~/riscv/bin` for the bare-metal toolchains.
Set `CPPHDL_CXX`, `CPPHDL`, `HDLCPP`, `VERILATOR` or `OPENC910_CROSS` to
override discovery. Set `OPENC910_CPU`, `OPENC910_CPUS4`, or `OPENC910_CPUS8` to
override affinity. The default selects up to one, four, or eight CPUs from the current
process's affinity mask and prefers distinct physical cores.

The original testbench is copied with retirement observation ports and explicit
initial values for its two watchdog counters. Without those initial values,
zero initialization triggers its no-retirement watchdog at cycle 1, before the
first reset. Both backends use the pinned processor RTL. `model_top.h` exposes
the converted SoC's signals. `run_cpphdl.cpp` supplies the host-side memory
load, reset sequence, console and success monitor. The HDLCPP conversion reads
the APB base definition from the same testbench used by Verilator. In its source
copies it renames the `clk_en` data ports to `cycle_enable` to keep them out of
HDLCPP's implicit clock handling.

The upstream bench leaves GPIO pads externally undriven. Conversion explicitly
marks those three hierarchy ports with `HDLCPP_OUTPUT_ONLY_INOUTS`, preserving
internal drive and readback with undriven bits zero in the two-state model.
This assumption does not cover a testbench that externally drives GPIO.

Each run script performs a traced validation and an untraced timed execution.
They must have identical cycle and retirement counts. Other backends must also
match original Verilator's ordered retirement PCs and counts. Execution time
excludes allocation and image loading but includes reset and simulation through
the success signature. Compilation and execution are reported separately.
