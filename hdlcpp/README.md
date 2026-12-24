# SystemVerilog Frontend

For a two-state integration with externally undriven bidirectional pads,
`HDLCPP_OUTPUT_ONLY_INOUTS=module.pad,module2.pad` explicitly lowers those ports
as outputs, retaining internal drive and readback. Undriven bits become zero.
This is an integration assumption, not general resolved-net simulation; do not
use it for ports driven from both sides. Apply the same setting to metadata and
conversion passes. The OpenC910 fixture uses it for its unconnected GPIO pads.

Ordinary conversion preserves `casez`/`casex` literal masks and first-match
priority, including wide and concatenated labels. `casez` does not treat `X` as
a wildcard. A bounded coverage proof makes the final branch unconditional only
when earlier labels plus that branch cover every two-state selector value.
`wildcard_cases.sh` checks 65,536 inputs against a C++ oracle and optionally
Verilator, native graph and optimize-combs.

Assignments in procedural `for` initializers and increments count as writes to
module-scoped loop counters. They must not become constant configuration in
`_assign()`: the final counter value remains observable after the loop. Locals
declared in the loop header stay local. `legacy_operators.sh` checks the counter
and indexed register writes against ordinary C++, Verilator and native graph.

Slang is pinned in `slang-revision.txt`. Do not build against a moving branch.
The setup script fetches that exact commit, checks it out detached, and refuses
to overwrite local changes. CMake rejects a different revision.

From the repository root, with CMake 3.28 or newer and a C++23 compiler:

```sh
bash hdlcpp/setup_slang.sh
cmake -S hdlcpp -B build/hdlcpp -DCMAKE_BUILD_TYPE=Release
cmake --build build/hdlcpp --target hdlcpp -j2
```

Alternatively, enable `CPPHDL_BUILD_HDLCPP` in the root CMake build to include
the frontend and its regressions in the main CTest suite.

The native-graph frontend supports conditional early returns in value functions,
including nested calls, `if`/`case` branches and statically bounded `for` loops.
A return captures the result on that control path; subsequent local computation
cannot replace it. Paths that reach the end use the function's implicit return
variable, which must be defined. Static-storage, output/ref argument and
observable-side-effect restrictions still apply. `hdlcpp_native_returns` checks
these cases against an independent C++ reference without Verilator.

## Selecting a native simulation scheduler

The HDLCPP benchmarks support serial execution and two parallel strategies
for a single simulation. These settings control the native simulator, not
SystemVerilog conversion or Verilator scheduling.

| Execution | How it works | Benchmark default |
| --- | --- | --- |
| Serial | One thread evaluates the graph cycle by cycle. | All designs at one thread |
| Spatial | Workers evaluate independent parts of the graph within a cycle. | CVA6, OpenC910 and OpenTitan Earl Grey at multiple threads |
| Temporal | Workers simulate predicted future cycle blocks. Only blocks whose starting state and host dependencies match are committed, in order. | OpenTitan Ibex, VeeR EH2, SERV, VexRiscv and Vortex at multiple threads |

Spatial scheduling favors large independent logic cones. Temporal scheduling
favors repetitive workloads and requires a checkpoint-aware testbench.
There is no automatic switch between these two strategies.

### Compare schedulers

From the repository root, run the same Ibex workload against Verilator:

```sh
# One-thread baseline
BENCH_THREADS=1 bash hdlcpp/tests/opentitan/.compare.sh

# Four threads, temporal
BENCH_THREADS=4 BENCH_TEMPORAL=1 bash hdlcpp/tests/opentitan/.compare.sh

# Four threads, spatial with adaptive dispatch
BENCH_THREADS=4 BENCH_TEMPORAL=0 CPPHDL_NATIVE_DISPATCH=auto bash hdlcpp/tests/opentitan/.compare.sh
```

Replace `opentitan` with `veer-eh2`, `serv`, [`vexriscv`](tests/vexriscv/README.md)
or `vortex` to compare those designs. Use
`bash hdlcpp/tests/compare-benchmarks.sh` for all seven matrix benchmarks.
`BENCH_THREADS` selects `1`, `4` or `8`; omit it for the default sweep.
VexRiscv also runs at `2` by default and accepts `BENCH_THREADS=2` directly.
On any `.compare.sh` or `compare-benchmarks.sh`, `--16_threads` adds a
16-thread build and run for both simulators. For example,
`BENCH_THREADS=4 bash hdlcpp/tests/compare-benchmarks.sh --16_threads`
compares 4 and 16 threads. The older `--8threads` selects **only** eight.

Each comparison rebuilds the simulators. For temporal runs, the `Temporal:`
log line reports accepted speculative blocks and cycles completed by extra
workers. The thread count is a budget, not a measure of utilization.

### Build and runtime controls

- **Build and run:** `BENCH_TEMPORAL=1` (default) enables temporal scheduling
  only in the four supported multi-thread runners. Set `BENCH_TEMPORAL=0`
  to use spatial scheduling instead. When using separate `.build_*.sh` and
  `.run_*.sh` scripts, set the same value for both: they select different
  build directories.
- **Runtime only:** On a spatial build with adaptive dispatch,
  `CPPHDL_NATIVE_DISPATCH=auto` (default) chooses serial or parallel execution
  based on recent graph activity. Use `serial` to run the compiled lanes on
  the caller or `parallel` to force worker dispatch. Neither changes the
  compiled graph nor disables temporal workers. Use `BENCH_THREADS=1` for
  the actual single-thread baseline.

Spatial scheduling normally assigns fixed lanes to workers. At graph
generation, requesting more tasks than workers with `native.tasks=N` enables
dynamic task distribution. See [native graph scheduling](../doc/native-graph-backend.md#experimental-local-evaluation-tasks)
and [adding temporal scheduling to another testbench](tests/temporal.md#using-another-design).
