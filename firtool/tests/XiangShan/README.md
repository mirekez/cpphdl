# XiangShan RV64 matrix benchmark

This test builds a single-core `MinimalConfig` from the pinned XiangShan
revision and boots one raw RV64 image in the upstream Verilator emulator and
the C++HDL simulator. The image compiles the same [matrix workload](../../rocket64_mmul.c)
used for Rocket64 and adds a bare-metal entry point, UART output, and a XiangShan
simulation trap. Each run must print the expected matrix signature and reach a
good trap before it counts toward the comparison.

## Build and run

Build and smoke-test the default simulators from this directory.

```sh
./.build_XiangShan.sh --run-tests
```

The default command builds Verilator and plain C++HDL. Select all backends to
include the optimized comb schedule and the native graph. Those backends update
the repository's `cpphdl` tool before lowering. Set `CPPHDL_TOOL` to use an
already built executable.

```sh
./.build_XiangShan.sh all --run-tests
```

| Backend | Build | Run |
| --- | --- | --- |
| Upstream Verilator | `./.build_XiangShan_verilator.sh` | `./.run_XiangShan_verilator.sh` |
| Direct C++HDL | `./.build_XiangShan_cpphdl.sh` | `./.run_XiangShan_cpphdl.sh` |
| Optimized combs | `./.build_XiangShan_cpphdl-optimize-combs.sh` | `./.run_XiangShan_cpphdl-optimize-combs.sh` |
| Native graph | `./.build_XiangShan_cpphdl-native-graph.sh` | `./.run_XiangShan_cpphdl-native-graph.sh` |

Run `./.compare.sh` to compare Verilator and native graph at 1, 4 and 8
simulation threads. Add `--16_threads` to include 16 threads for both
simulators. It builds missing configurations at `-O2` and checks that
their checksums and simulated core cycle counts match. Use `--runs 3` to
repeat each configuration or `--rebuild` to invoke the build scripts again.
Each thread count gets one row with Verilator and native graph compile and
run times in seconds. Compile time measures the entire backend build command,
including any generation and linking it performs. A skipped build shows
`cached`; `--rebuild` times both builders but can reuse intermediate files.
Speedup is the Verilator median run time divided by the native graph median
run time at the same thread count, excluding build time. Each comparison
saves its logs, timings, and summary under `build/logs/compare.*`. Set
`XIANGSHAN_THREADS=4` when invoking a Verilator or native-graph build or run
script directly.

The comparison defaults to the full workload of eight 16×16 rounds plus the
RV64 instruction checks. Set `XIANGSHAN_WORKLOAD=short` for one 4×4 round, the
default for the individual run scripts. For an existing simulator build,
`./.build_XiangShan_workload.sh` rebuilds both images without rebuilding the
simulators.

```sh
./.compare.sh
```

The RV64 workload and every simulator backend compile with `-O2`. Verilator
uses `-O2` for RTL translation and for the fast model code, slow model code,
and runtime library. The simulator binaries are under `build/o2/` and link
the C++ standard library and GCC runtime statically. Verilator also links
atomic support statically when it is needed. The comparison relinks or
rebuilds cached simulators that use these shared compiler runtimes.

## Tools and artifacts

The build requires Linux, Git, curl, GNU Make and time, CMake, Python 3, Java 17,
Verilator 5, a C++23 host compiler with static C++ runtime archives, host
binutils, and an RV64 bare-metal GCC with binutils.
Set `JAVA_HOME` to a JDK 17 installation if your default Java is older.
The workload builder searches `$RISCV_HOME/bin` before `PATH` for
`riscv64-unknown-elf-` or RV64-capable `riscv32-unknown-elf-` tools. Set
`CROSS_COMPILE` to a prefix including the trailing hyphen to override discovery.
The workload supplies its own startup code, UART output and freestanding
headers in `workload/`; it does not require a target C library.
The installer fetches the
pinned XiangShan source and submodules into `XiangShan/` and downloads the
revision's Mill launcher if needed. It uses this repository's locked CIRCT SDK
for the upstream SystemVerilog lowering and compiles a separate patched
firtool for direct C++HDL export. `CPPHDL_CIRCT_PREFIX` and `CPPHDL_FIRTOOL`
can reuse an SDK and exporter already installed elsewhere.

The local XiangShan patch skips packaging prebuilt reference binaries and
retains the trap status and PC in XiangShan's basic DiffTest configuration.
Chisel writes FIRRTL before the selected firtool starts, so the JVM and the
lowering pass can use the same memory in succession.
Both backends use this configuration with reference comparison disabled.
Both runners preload the same raw image into 128 MiB of simulated RAM before
reset. They boot through the same flash trampoline. The C++HDL runtime
implements the simulator's flash, memory, UART, and trap interfaces.

The standard one- and four-thread native graph builds use branchless updates
to mark downstream chunks dirty. The four-thread build combines repeated
invalidations of the same consumer and groups related register and memory
transactions by hierarchy to reuse their shared combinational logic. The
caller evaluates graph logic alongside the three worker threads and runs
the host callbacks after the graph commits.
The binaries live in `build/o2/native-graph-branchless` and
`build/o2/threads-4/native-graph-branchless-compact`, respectively. Both builds
reuse the model partitions in `build/o2/native-graph/partitions`.

Set `XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE=128` when building or comparing to
test finer dirty tracking in chunks dominated by the out-of-order backend's
`ctrlBlock`. The setting requires delta memoization. Each size has a
separate cached build. In the full matrix workload, 128-node chunks reduced
retired host instructions at both thread counts and took slightly longer
to run. Use `XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE=0` to select the standard
512-node chunks.

- `XIANGSHAN_BUILD_JOBS`, `CPPHDL_BUILD_JOBS`, `CPPHDL_FIRTOOL_JOBS`, and
  `CPPHDL_GRAPH_JOBS` default to one. They control the local XiangShan Make
  and Mill builds, the C++HDL simulator compile, the firtool exporter compile,
  and native graph partitioning, respectively. FIRRTL lowering and export use
  serial MLIR passes. `XIANGSHAN_THREADS` separately selects simulator threads.
- `XIANGSHAN_JAVA_HEAP` controls the Chisel elaborator heap and defaults to
  `9G`. The Mill JVM and simulator generation also need host memory. If
  elaboration runs out of heap and your machine has spare RAM, rerun with
  `XIANGSHAN_JAVA_HEAP=12G ./.build_XiangShan.sh`.
- The build prefers `clang++` on `PATH` or in the repository's `.conda/bin`
  directory for both Verilator and C++HDL. GCC can use substantially more
  memory on large generated files. Set `CXX` to select another compiler.
- `CPPHDL_OPTIMIZE_THREADS` selects execution threads for the optimized
  backends. The default is one.
- The native graph uses delta memoization and invalidates its internal RAM
  read caches on writes. The host harness accesses the graph through ports.
  The harness initializes disabled host outputs to zero and skips their
  callbacks during simulation. The simulator prints its thread count,
  memoization, write tracking, memory ownership, and active host count at startup
  and via `--build-info`.
  Set `XIANGSHAN_NATIVE_MEMOIZE_DELTAS=0` when building an uncached comparison.
- `XIANGSHAN_TIMEOUT` and `XIANGSHAN_MAX_CYCLES` default to `7200s` and
  `100000000`. They apply to every backend.

The generated C++HDL and the workload ELF, raw image, and disassembly are
under `build/`. Upstream FIRRTL and SystemVerilog are under `XiangShan/build/`.
