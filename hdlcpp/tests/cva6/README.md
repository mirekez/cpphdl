# CVA6 integer matrix multiply benchmark

Run from this directory on Linux:

```bash
./.build_all.sh
```

`./.build_all.sh` fetches the pinned CVA6 checkout, builds the bare-metal RV32
workload, converts the RTL with HDLCPP, and builds Verilator and C++HDL native
graph at 1, 4, and 8 threads, in that order. `./.compare.sh` rebuilds and runs
the same pairs. Set `BENCH_THREADS` to 1, 4, or 8 to select a single pair.
The benchmark runs the [shared matrix workload](../matrix_multiply_large.cpp)
on `cv32a6_imac_sv32`: five 32×32 integer matrix multiplies (163,840 MACs).

## Prerequisites

- Built `cpphdl` and `hdlcpp` from this repository. A Release build speeds
  up SystemVerilog conversion. [Project build instructions](../../../README.md#enable-hdlcpp-build)
- Clang with C++23 support and static host C++, GCC, and atomic runtime libraries,
  an RV32-capable bare-metal RISC-V GCC/G++ toolchain, Bash 5, Python 3,
  GNU make, GNU awk, GNU coreutils, Git, patch, gzip and util-linux (`flock`,
  `setsid` and `taskset`). Building the bundled FESVR also needs a host C
  compiler, binutils and the device-tree compiler (`dtc`).

The scripts look for Verilator **5.050**. If it is unavailable, they fetch and
build that release in the work root using Autoconf, GCC/G++, Flex, Bison and
Perl. An explicit `VERILATOR` points to an existing installation.

On the first run, Git clones the pinned source into `./cva6`. That checkout
contains the Spike sources used to build the FESVR static library locally.
Build and run artifacts go under `./build` next to the scripts. Set
`CVA6_WORK_ROOT` to place them elsewhere. Use Linux paths without whitespace
for the upstream Makefile.

| Environment variable | Default |
| --- | --- |
| `CVA6_SRC` | `./cva6` relative to this fixture |
| `CVA6_WORK_ROOT` | `./build` relative to this fixture |
| `RISCV` or `RISCV_HOME` | `$HOME/riscv`. `RISCV` takes precedence when both are set. |
| `CVA6_CROSS_COMPILE` | Find `riscv32-unknown-elf-` or `riscv64-unknown-elf-` under `$RISCV/bin` or on `PATH` |
| `SPIKE_INSTALL_DIR` | FESVR built in the work root. An override must include the matching FESVR headers (including `dtm.h` and `elfloader.h`) and `lib/libfesvr.a` |
| `HDLCPP` | `build/hdlcpp/Release/hdlcpp`, `build/hdlcpp/hdlcpp`, `hdlcpp/build/hdlcpp`, or `PATH` |
| `CPPHDL` | `build/Release/cpphdl`, `build/cpphdl`, or `PATH` |
| `CPPHDL_CXX` | `clang++` on `PATH`, with a fallback to the project's `.conda/bin` |
| `VERILATOR` | Verilator 5.050 on `PATH`, in the project's `.conda/bin`, or built under the work root |
| `CVA6_CPU`, `CVA6_CPUS4`, `CVA6_CPUS8`, `CVA6_CPUS16` | First 1, 4, 8 or 16 CPUs allowed by the caller's CPU affinity |

A cross-compiler prefix can be a name on `PATH` or an absolute path such as
`/opt/riscv/bin/riscv64-unknown-elf-`. The compiler must support
`-march=rv32imac_zicsr_zifencei -mabi=ilp32`. The workload links statically
using its own startup and runtime objects. The Verilator host build uses the
headers and static archive from `SPIKE_INSTALL_DIR` together.

## Build and run separately

```bash
./.build_cva6.sh
./.build_cva6_cpphdl-native-graph.sh
./.run_cva6_verilator.sh
./.run_cva6_cpphdl-native-graph.sh
```

The first entry point prepares the source, workload, FESVR and Verilator
baseline. The native graph build generates the shared HDLCPP conversion on
demand. `./.build_cva6_hdlcpp.sh` can also build that conversion separately.
Use the same overrides for each command.

The shared runner (`run_cpphdl.cpp`) loads the RV32 ELF through FESVR and
checks completion through the converted RVFI tracer. `model_native.cpp` and
`model_default.cpp` implement `model_api.h` for the native graph and ordinary
C++HDL builds. The latter also handles optimized combs. The converted RTL
and generated model sources stay in the work root.

Both `./.build_all.sh` and `./.compare.sh` accept `--all` to add C++HDL with
`--optimize-combs` and default C++HDL. Every comparison rebuilds the workload,
conversion, and simulators. Use `./.build_all.sh --rebuild` for a clean build
without running the comparison. Verilator and native graph C++ builds use the
simulator thread count as the build job limit.
Run `./.compare.sh --16_threads` to add the 16-thread Verilator and native graph
builds and runs to the default 1, 4 and 8 threads.
Run `./.compare.sh --8threads` to compare only the eight-thread simulators,
or `./.build_all.sh --8threads` to build them. The comparison saves
`comparison-8threads.tsv` and uses the eight-thread Verilator retirement trace.

To retry the 16-thread pair after an interrupted comparison, keep the same
toolchain and work root. These commands reuse the existing ELF and verified
HDLCPP conversion and rebuild only stale or missing simulators:

```bash
./build.sh build verilator-16threads
./build.sh run verilator-16threads
./build.sh build cpphdl-native-graph-16threads
./build.sh run cpphdl-native-graph-16threads
```

## Reading the results

The comparison writes `comparison.tsv` and `conversion-time.txt` under the
work root. The build times for individual simulators include backend lowering,
compilation and linking. The shared HDLCPP conversion time is recorded once.

The host timing patch measures the work loop after reset and ELF loading.
Both simulators use the same ELF and must return checksum `0xe33a45c5`.
The Verilator run establishes the cycle count and ordered integer commit trace,
so a different supported compiler can produce a different instruction stream.
Each C++HDL validation run must match Verilator's cycle count, PCs, instruction
bits, and integer destination registers and values. The timed C++HDL run
checks completion and checksum again. Verilator still formats its RTL trace
during the timed run. C++HDL collects its comparison trace in a separate run.

The report divides Verilator work time by backend work time at the same thread
count.
Per-run results and diagnostic logs are under `runs/` and `logs/` in the
work root.
