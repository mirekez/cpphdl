# 1.5

 - Native Graph Simulation – high-performance multithreaded simulation with adaptive scheduling, memoization and parallel execution
 - HLS – optional high-level synthesis layer over C++RTL, OpenMP parallelization, floating-point arithmetic, threads and FIFOs
 - Synthesis – floating pipeline retiming, FPGA DSP mapping, BRAM inference and memory optimization
 - Analog – analog circuit modeling, mixed-signal simulation and ASIC physical layout workflows
 - FIRRTL integration – direct FIRRTL-to-C++RTL conversion through CIRCT
 - HDLCPP – improved SystemVerilog to C++RTL conversion and native graph generation
 - Benchmarking – eight major RISC-V designs compared against Verilator with up to 16 threads.
 - Portability – fully static compiler binaries, improved Conda integration and CPU compatibility
 - Quality – extensive compiler fixes, regression tests, documentation and new hardware examples

# 1.4

 - improved Tribe CPU and L1/L2 cache timing, memory primitives, and FPGA timing-analysis support
 - fixed implicit template instantiation, interface hierarchy connections, structured ports, localparams, and wide-bus-to-bool conversion
 - expanded regressions and generated RTL examples; updated documentation, architecture diagrams, and C++HDL CLI help

# 1.3

 - asynchronous resets initial code
 - CDC initial code and tests

# 1.2

 - Multicore Tribe CPU and multicore L2Cache
 - Tribe cpu has SD(H) device and ethgig device, ping works from Linux
 - several bugs in C++ templates conversion are fixed
 - several bugs in L2 Cache are fixed
 - --optimize-combs experimental mode in development
 - hdlcpp tool in development

# 1.1

 - more tests and examples: code/TemplateStaticCall.cpp, code/TypeTemplateModule.cpp
 - Linux kernel 6.19 is noe used instead of v5 in linux tests
 - some bugs fixed in the Tribe RISC-V CPU L1/L2 cache and checkpoints after stress-ng testing on Linux
 - _system_clock global variable is mandatory now to define in .cpp source of the project

# 1.0

 - lots of tests in examples/ and tests/
 - Tribe RISC-V CPU is developed in tribe_cpu/ folder and has it's own tests/ and linux/ folders for running Linux demo in simulator
 - experimental backwards SV->CPP conversion tool hdlcpp/
 - wrote documents "best_practice" and "tribe_cpu"
 - added CHANGELOG.md
