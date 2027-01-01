# Chipyard Rocket Simulation with C++HDL

This integration exports Chipyard FIRRTL directly to C++HDL and builds Rocket64
simulators. The SystemVerilog/Verilator flow is retained for comparison.

## Requirements

The bootstrap clones Chipyard into `firtool/chipyard` at the commit in
[revisions.json](revisions.json) and initializes the required submodules at
their pinned revisions. If `$HOME/chipyard/chipyard` already contains a
prepared checkout, the bootstrap links to it. Set `CHIPYARD_SOURCE_DIR` to
select a different prepared checkout. Have `conda` on `PATH` for a fresh build.
The build installs Chipyard's pinned lean Conda environment and RISC-V tools
when needed.

Build and run scripts validate the pinned revisions, including nested submodules
and the Rocket and Diplomacy overrides. Existing checkouts at the pinned commits
retain their local patches. CIRCT uses the matching `firtool-1.75.0` SDK, and the
installer builds a separate exporter for C++HDL.

## Build and Run

Run these commands from `firtool/`, after configuring the main C++HDL build:

```sh
cmake --build ../build --target cpphdl --parallel 2
./.build_all.sh --run-tests
```

This validates the checkout, applies the integration/exporter patches, prepares
the SDK, builds firtool, then builds all four backends. The plain C++HDL step
invokes `.build_chipyard.sh`. With `--run-tests`, the matrix smoke tests run
after all builds finish. Existing build artifacts are reused incrementally.

| Backend | Flow | Build Script | Run Script |
| --- | --- | --- | --- |
| Verilator | FIRRTL -> SystemVerilog -> Verilated C++ | `.build_rocket64_verilator.sh` | `.run_rocket64_verilator.sh` |
| Plain C++HDL | FIRRTL -> C++HDL hierarchy | `.build_rocket64_cpphdl.sh` | `.run_rocket64_cpphdl.sh plain` |
| Optimized combs | C++HDL -> scheduled comb functions | `.build_rocket64_cpphdl-optimize-combs.sh` | `.run_rocket64_cpphdl-optimize-combs.sh` |
| Native graph | C++HDL -> per-module graphs -> linked executable | `.build_rocket64_cpphdl-native-graph.sh` | `.run_rocket64_cpphdl-native-graph.sh` |

"Verilator" means Chipyard's RTL simulation flow. "Native graph" runs
hardware through C++HDL's graph runtime without Verilator, retaining C++ host
models for UART, TSI and DRAM. Individual build scripts do not run tests.

### Useful Controls

- `CHIPYARD_BUILD_JOBS`: RISC-V library and Verilator build parallelism.
- `CPPHDL_BUILD_JOBS`, `CPPHDL_FIRTOOL_JOBS`, `CPPHDL_GRAPH_JOBS`: C++ compilation,
  exporter compilation, and graph-extraction jobs, respectively. Defaults are 1.
- `CPPHDL_OPTIMIZE_THREADS`: native-graph execution threads, including the caller;
  selected at build time, default 1.
- `ROCKET64_NATIVE_SCHEDULE=auto` (default): memoize deltas, track writes to
  graph-owned memory and use branchless invalidation. Parallel builds group
  transactions by hierarchy and distribute output and RAM work across lanes.
  Host callbacks consume the published snapshot after graph commit. Set
  `ROCKET64_NATIVE_SCHEDULE=legacy` to compare the previous linker defaults.
- `ROCKET64_NATIVE_PROFILE=1`: compile dispatch and per-lane timing diagnostics
  into the native simulator. Look for `cpphdl_dispatch_` lines in the run log.
  Leave profiling off for performance measurements.
- When the compiled worker count exceeds `nproc`, the native runner limits
  spinning to 64 iterations unless `CPPHDL_NATIVE_SPIN` or
  `CPPHDL_NATIVE_SPIN_LIMIT` is set.
- `CPPHDL_REGENERATE=0`: reuse exported C++HDL;
  `CPPHDL_REOPTIMIZE_COMBS=0`: also reuse an optimized comb schedule.
- `CPPHDL_CONFIG`: configuration for C++HDL backends, default `RocketConfig`.
- `CPPHDL_TOOL`, `CPPHDL_GRAPH_CXX`: override the converter and graph host compiler.
- `CPPHDL_GRAPH_PARTITION_TOOL`: path to the `cpphdl-graph-partitions` executable
  (defaults to the converter's directory). Rocket builds or refreshes it in
  the project's configured `build/` directory before export. Explicit overrides
  and external build directories are checked but never rebuilt.
- `CPPHDL_GRAPH_LINK_SOURCE`: override the graph linker source, normally
  `tools/cpphdl-graph-link.cpp` alongside the C++HDL include directory.
- `CPPHDL_TIMEOUT`, `CPPHDL_MAX_CYCLES`: C++HDL run limits;
  `RV64_TIMEOUT`, `RV64_MAX_CYCLES`: Verilator run limits.

For example, build and run a three-thread graph simulator:

```sh
CPPHDL_BUILD_JOBS=2 CPPHDL_GRAPH_JOBS=2 CPPHDL_OPTIMIZE_THREADS=3 \
  ./.build_rocket64_cpphdl-native-graph.sh
./.run_rocket64_cpphdl-native-graph.sh
```

Artifacts and logs are under `chipyard/cpphdl-build/RocketConfig/`: `plain/` for
plain C++, `native-graph/` for graphs, and the directory itself for optimized
combs. Graph extraction caches are in `native-graph/runtime/partitions/`.
Verilator artifacts are under `chipyard/sims/verilator/`.

## Simulator comparison

Run `./.compare.sh` to compare Rocket64 Verilator and C++HDL native graph
at 1, 4 and 8 simulation threads. Add `--16_threads` to include 16 threads
for both simulators. It uses a prepared Chipyard checkout,
builds missing configurations at `-O2`, and preloads the same matrix ELF into
simulated RAM on both backends. Use `--runs 3` for medians or `--rebuild` to invoke
the build scripts again. The summary and per-run logs are under
`benchmarks/rocket64/compare.*`.

To rebuild the partition generator manually before running the comparison:

```sh
# From the repository root
cmake --build build --target cpphdl-graph-partitions
firtool/.compare.sh --16_threads
```

For the stock Rocket runtime the comparison samples constant plusarg readers
once and updates one-bit digital pads directly after each graph step. It keeps
the host enable checks and the original one-cycle delay. Use
`ROCKET64_FAST_HOSTS=0 firtool/.compare.sh --16_threads` for the original
callback path, including when using locally modified Chipyard host models.
Extra host sources, include directories or combinational hosts automatically
disable this optimization. The two paths use separate native build directories.

The comparison keeps separate native caches for the default, legacy, balanced
(`CPPHDL_BALANCE_LANES=1`) and profiled builds. Previously cached native
simulators are used only with the legacy schedule. The standalone build and
run scripts continue to use the most recent successful build in their runtime
directory.

Each thread count gets one row with Verilator and native graph compile and
run times in seconds. Compile time measures the entire backend build command,
including any generation, workload preparation and linking it performs.
`cached` means the build was skipped. Use `./.compare.sh --rebuild` to time
both builders; they can still reuse intermediate files. Speedup is the
Verilator median run time divided by the native graph median run time at
the same thread count, excluding build time. To measure native scaling instead,
divide the native 1-thread time by the native time at each thread count.
Use `ROCKET64_NATIVE_PROFILE=1` to inspect dispatch timing in the native logs.
For scaling measurements, avoid requesting more threads than available CPUs.

### XiangShan native scaling

From `firtool/tests/XiangShan`, compare the same native executable and RAM
image with and without pinning. Use an idle host and repeat both settings.

```sh
export XIANGSHAN_THREADS=8 XIANGSHAN_WORKLOAD=full
./.run_XiangShan_cpphdl-native-graph.sh
XIANGSHAN_NATIVE_PIN=1 ./.run_XiangShan_cpphdl-native-graph.sh
XIANGSHAN_NATIVE_STATS=1 ./.run_XiangShan_cpphdl-native-graph.sh
```

Both options default to off. On Linux, `XIANGSHAN_NATIVE_PIN=1` binds each
lane of a multithreaded graph to a distinct physical core within the process
CPU mask. It fails if there are not enough cores. This does not reserve CPUs
against other jobs. `XIANGSHAN_NATIVE_STATS=1` reports serial and parallel
steps (including reset) and cumulative active nodes per task for adaptive
graphs. These are work counts, not timings. A zero serial count means forcing
`CPPHDL_NATIVE_DISPATCH=parallel` would not change those dispatch decisions.

For an existing default eight-thread build with unchanged generated model
and toolchain, update just the harness before trying the new options:

```sh
dir=build/o2/threads-8/native-graph-branchless-scoped
python3 prepare_model.py graph-hosts "$dir/partitions" --generated "$PWD/build/generated"
cmake --build "$dir" --target cpphdl-XiangShan-sim
```

## Current Measurements

Measured on **2026-10-12**, on a four-vCPU Ryzen 5 5600H VM. Each executable was
compiled from fresh model/object directories with **two build jobs**. Runs were
sequential, with no competing builds; execution times are medians of three runs.

The workload was the same `rocket64-mmul.riscv` ELF: **16x16 integer matrix
multiplication, eight rounds**. Both flows used ELF preload and the default
`mm_magic_t` memory model, without DRAMSim timing or waveform tracing. Verilator
5.022 used GCC 13.2 at `-O3`; native graph used Clang 21.1.3 at `-O2`, with the
then-default (now legacy) lane policy. Thread counts below are execution threads,
not build jobs.

| Backend | Threads | Clean C++ Compile/Link | Run Median |
| --- | ---: | ---: | ---: |
| Verilator | 1 | 111.64 s | 163.57 s |
| Verilator | 2 | 115.23 s | 105.93 s |
| Native graph | 1 | 34.68 s | 16.30 s |
| Native graph | 2 | 41.67 s | 11.93 s |
| Native graph | 3 | 44.88 s | **11.68 s** |
| Native graph | 4 | 45.72 s | 15.22 s |

**Conversion is separate from C++ compilation:** Verilator's SystemVerilog-to-C++
generation took 19.97 s for one thread and 20.13 s for two. The graph flow took
18.35 s to export FIRRTL to C++HDL, 423.47 s to extract all 389 module types, and
3.64 s to link/emit the three-thread model. Extraction was fresh and shared across
the graph thread variants; subsequent builds can reuse unchanged partitions.
These timings exclude Chisel elaboration, FIRRTL-to-SystemVerilog export,
toolchain installation, building the converters, and CMake configuration.

Three-thread native graph had the lowest measured runtime: **9.07x faster than
two-thread Verilator**, and 14.00x faster than one-thread Verilator. Two-thread
graph was almost as fast while using less CPU time; four threads were slower.
Native graph compiles and runs faster here, but its cold frontend conversion is
more expensive. These are complete workload timings with different simulation
engines, not a universal speedup or proof of cycle-by-cycle equivalence.

All **18 timed runs passed** with signature `0xe49d58d75696cd28`; graph runs each
completed in 695870 cycles. Plain C++ and optimized-comb backends also passed the
matrix smoke test, but were not included in this timed comparison.

For an individual Verilator run, set `RV64_PRELOAD=1` to use the comparison's
ELF loading path. The Verilator run script defaults to TSI loading, and the
graph runner always preloads. The October measurements also used
`+verilator+seed+1`. Changing Verilator's
`VERILATOR_THREADS` requires regenerating its model, not just rerunning make
against cached artifacts.

## Integration Checks

`CPPHDL_MAKE_FIRTOOL` defaults to `OFF`. Enable it to build the patched
FIRRTL frontend and three C++ tests. Use the LLVM and MLIR 21.1.3 packages
in `requirements.yaml`. The first build downloads a pinned CIRCT source archive
and builds firtool against the same LLVM as C++HDL. No prebuilt Chipyard SDK,
external `firtool-cpphdl`, or Python test driver is needed.

```sh
cmake -S . -B build -DCPPHDL_MAKE_FIRTOOL=ON
cmake --build build --target firtool_emitter_support firtool_firrtl_checks -j4
ctest --test-dir build --output-on-failure -R '^firtool_(emitter_support|external_parameters|wide_multiply)$'
```

These tests require `BUILD_TESTING=ON` (the default) but not `CPPHDL_BUILD_TESTS`.
The emitter test runs single-file and split C++HDL and checks error diagnostics.
The other two start with FIRRTL files and verify external parameter metadata
and wide products in plain C++ and the native graph.

The one- and three-thread partition tests use `CPPHDL_BUILD_TESTS=ON` and do
not require CIRCT. The C++ partitioner is built beside the converter; set
`CPPHDL_GRAPH_PARTITION_TOOL` to override its location in benchmark scripts.
With both options enabled, run all five tests:

```sh
cmake --build build --target firtool_partition_checks -j4
ctest --test-dir build --output-on-failure -L firtool
```
