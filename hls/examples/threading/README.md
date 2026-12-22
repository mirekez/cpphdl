# A threaded integer transformer

This example lowers the complete forward pass of the [integer LLM fixture](../llm/Transformer.h)
into two independently scheduled HLS kernels. The input is a token ID. The
output is the greedy next-token ID, with eight signed Q16.48 logits written to
memory. The example needs only cpphdl and its test toolchain. All model weights
are deterministic and untrained.

## Run

From the cpphdl root, use a fresh build directory with the HLS test toolchain
and Verilator available.

```sh
cmake -S . -B build/threading -DCPPHDL_BUILD_TESTS=ON -DCPPHDL_BUILD_HLS_TESTS=ON
cmake --build build/threading --target hls_threading_checks -j 6
ctest --test-dir build/threading -L threading -V
```

The `threading` label includes the LLM example and the focused tests in
[`Thread.cpp`](../../tests/Thread.cpp) and [`ThreadFifo.cpp`](../../tests/ThreadFifo.cpp).
The focused tests exercise independent instances of the same delayed or
pipelined worker, and 13-bit channels with capacities two and eight.
Use `-R '^hls_threading_llm_'` instead of `-L threading` to run just the example.
Without Verilator, CMake registers the native tests only.
The native wrapper executes each command as a C++ transaction. Only the RTL
test measures the scheduled worker clocks and external memory handshakes.
The RTL test keeps its conversion, build and simulation logs under
`build/threading/hls/examples/threading/rtl-test/`.

## Thread contract

```text
token ID -> Attention -> ThreadFifo<64, 4> -> FeedForward -> next token ID
               |                                  |
         bank 0 reads                      bank 1 reads/writes
         private KV state                  logit rows in bank 1
```

[Workers.h](Workers.h) contains ordinary C++ methods. The model has one
layer, four hidden features, two query heads sharing one KV head, eight
intermediate channels and four context positions. Attention owns the
embedding lookup, input RMSNorm, Q/K/V, RoPE, causal attention and output
residual. FeedForward owns the second RMSNorm, gated MLP, down residual,
final RMSNorm, tied vocabulary projection and argmax. Both use full 128-bit
accumulation and round once per dot product. See the original
[arithmetic notice](../llm/NOTICE.md) and [license](../llm/LICENSE.int-llm).

[ThreadedLlm.cpp](ThreadedLlm.cpp) connects two
`Thread<ClockedMemory<Methods, 32, true>>` objects to distinct 64-bit
`ExternalMemoryIf<>` ports. Each object owns its local arrays. The top
moves data through ready/valid handshakes without assuming command latency.

- A valid token is accepted only at the start of a row. Attention computes
  the row on its first command and returns one saved word per command.
- A single-producer, single-consumer FIFO holds four 64-bit words. It
  preserves the signed activation bits. The consumer receives each word
  as two 32-bit arguments and the ordered word index as its third argument.
- The first three consumer responses are internal acknowledgements. The
  fourth returns the winner plus one, so token zero is distinguishable
  from an acknowledgement. The top removes that offset.
- Known prompt tokens can overlap across the two workers. For greedy
  generation, the caller feeds the accepted result back as the next input.
- Reset the top and both memory controllers together, discarding pending
  replies. Reset starts a new sequence. Invalid IDs and a fifth position
  are refused. A memory error raises `fault_out` and requires reset.

The two banks use disjoint byte addresses so the native binding can model
both with one allocation. Bank 0 starts at zero and bank 1 at
`L::words * sizeof(Q)`. Each uses the original weight offsets relative to
its base. Only the tied embedding table is replicated. Bank 1 stores logit
row `p` at word `logits + p * C::vocab` relative to that base.

## Regression

[Test.h](Test.h) runs the same test in native C++ and generated SystemVerilog
with Verilator. It compares every logit and ID against a separate
`integer_llm::Transformer<SmallModel>` with `NativeDot`.

| Run | Input | Expected output IDs |
|---|---|---|
| Prompt | 1, 6, 0, 3 | 5, 2, 2, 2 |
| Greedy feedback | Start with 2 | 4, 0, 2, 2 |

The tests cover FIFO wraparound, full occupancy, stalled output stability,
reset with an activation in flight and context bounds. The RTL run also
checks independent bank ownership, randomized request stalls, delayed
replies, errors on each port and concurrent memory activity during prompt
processing. [Run.py](Run.py) checks that the generated top contains both
thread kernels and the FIFO, and rejects DPI callbacks. These are functional
checks on a small fixture. They do not establish a placed FPGA frequency.
