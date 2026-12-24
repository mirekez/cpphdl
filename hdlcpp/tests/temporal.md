# Native simulation across cycle blocks

The OpenTitan Ibex, VeeR EH2, SERV and Vortex benchmark runners use temporal scheduling
by default for multi-thread native builds. The thread count is a budget,
including the caller. A scalar graph executes each block. The timing includes
learning, launching workers, discarded work, validation and publishing results.
There is no prior run, saved trace or warmup file.

From the repository root, with the usual benchmark toolchain installed:

```sh
cd hdlcpp/tests/opentitan
./.build_opentitan_cpphdl-native-graph-4threads.sh
./.run_opentitan_cpphdl-native-graph-4threads.sh
```

Set `BENCH_TEMPORAL=0` for **both** build and run to compare against the
within-cycle graph scheduler. The two modes use separate build directories.
Verilator and one-thread native runs step the same cycle callback serially.
The temporal log reports accepted speculative blocks and the total cycles
contributed by workers other than the caller.

## Using another design

1. Generate a one-thread, write-tracked model with `cpphdl-graph-emit` and
   `--checkpoints`. Use explicit input clocks and a deterministic model
   without external side effects. Keep the model's memory dimensions fixed.
2. Pass the model, host state, cycle limit, thread budget, cycle callback,
   marker callback and statistics to `cpphdl::graph_runtime::runTemporal`
   in `include/cpphdl_graph_temporal.h`. The cycle receives a model, a host
   and an absolute cycle number starting at one. Return true on completion.
   The scheduler returns the completion cycle, or zero on timeout.
3. Return an optional unsigned marker after a cycle, for example a transaction
   address when a request is valid. Repeated marker intervals suggest block
   lengths. They do not prove correctness. Irregular work may stay serial.
4. Keep all effects local. A fresh worker host must implement `start(source)`,
   `valid(current)` and `publish(current)`. Copy input state at start, verify
   every dependency against the committed host, then publish only the block's
   changes in order. Buffer traces, counters and console output. Do not use
   shared mutable captures, wall-clock inputs or direct device I/O.

The predictor extrapolates the last two strides for each state word. When
neighboring words behave like a split counter, it learns how much the high
word advances on a carry. A previously productive marker can suggest a
period again, but the scheduler samples fresh state before predicting.

A speculative block is eligible only when its initial ports, registers,
clock histories and mutable model memories exactly match the preceding
block's final state, and the host validates its external inputs. A mismatch
discards the block and all later work. After a small state mismatch, the
scheduler can retry up to three times using the last committed state and
updated strides. A host conflict or large state change ends the batch.
See `benchmark-blocks.h` for RAM validation and the Vortex
runner for validating outstanding responses. Memory usage grows with the
worker count and buffered output size; prefer within-cycle scheduling for
large memories, non-repeating workloads or irreversible host effects.
