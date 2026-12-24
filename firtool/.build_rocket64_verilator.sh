#!/usr/bin/env bash

set -euo pipefail

PRODUCT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CHIPYARD_ROOT="$PRODUCT_ROOT/chipyard"
BUILD_JOBS="${CHIPYARD_BUILD_JOBS:-1}"

if [[ ! "$BUILD_JOBS" =~ ^[1-9][0-9]*$ ]]; then
  echo "error: CHIPYARD_BUILD_JOBS must be a positive integer" >&2
  exit 1
fi

if [ ! -f "$PRODUCT_ROOT/.build_chipyard.sh" ]; then
  echo "error: missing $PRODUCT_ROOT/.build_chipyard.sh" >&2
  exit 1
fi
# Loading the product build library changes directory to the Chipyard root.
# shellcheck disable=SC1091
source "$PRODUCT_ROOT/.build_chipyard.sh"

require_clean_enough_checkout
prepare_chipyard_environment
apply_local_fixes
source_chipyard_env
export RISCV="$ROOT/.conda-env/riscv-tools"
export PATH="$RISCV/bin:$PATH"
sdk=${CPPHDL_CIRCT_PREFIX:-"$ROOT/tools/circt-cpphdl-sdk"}
if [[ -z ${FIRTOOL_BIN:-} ]]; then
  if [[ -x "$sdk/bin/firtool" ]]; then
    export FIRTOOL_BIN="$sdk/bin/firtool"
  else
    install_circt
  fi
fi
configure_host_compilers

step "Generate RocketConfig SystemVerilog"
CHIPYARD_DISABLE_OPTIONAL_MODULES=1 make_with_sbt_retry \
  make -C sims/verilator CONFIG=RocketConfig verilog -j"$BUILD_JOBS"

step "Build SystemVerilog/Verilator RocketConfig simulator"
sim="$CHIPYARD_ROOT/sims/verilator/simulator-chipyard.harness-RocketConfig"
verilator_options=()
if [[ -n ${RV64_VERILATOR_BUILD_DIR:-} ]]; then
  threads=${RV64_THREADS:-1}
  [[ $threads =~ ^(1|4|8|16)$ ]] || { echo 'error: RV64_THREADS must be 1, 4, 8 or 16' >&2; exit 2; }
  sim="$RV64_VERILATOR_BUILD_DIR/simulator-chipyard.harness-RocketConfig"
  mkdir -p "$RV64_VERILATOR_BUILD_DIR"
  verilator_options=("sim=$sim" "model_dir=$RV64_VERILATOR_BUILD_DIR/obj" "VERILATOR_THREADS=$threads"
    "VERILATOR_OPT_FLAGS=-O2 --x-assign fast --x-initial fast --output-split 10000 --output-split-cfuncs 100"
    "SIM_OPT_CXXFLAGS=-O2" "OPT_FAST=-O2" "OPT_SLOW=-O2" "OPT_GLOBAL=-O2")
fi
build_simulator RocketConfig "${verilator_options[@]}"
if [[ -n ${RV64_VERILATOR_BUILD_DIR:-} ]]; then
  grep -Eq "::threads\(\) const[[:space:]]*\{[[:space:]]*return ${threads};" \
    "$RV64_VERILATOR_BUILD_DIR/obj/VTestDriver.cpp" || {
    echo "error: Rocket Verilator model did not emit $threads simulation threads" >&2
    exit 1
  }
fi

step "Build RV64 matrix-multiply test for Verilator"
workload_dir=${RV64_WORKLOAD_DIR:-"$CHIPYARD_ROOT/tests/build"}
"$CMAKE_BIN" -S tests -B "$workload_dir" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG"
"$CMAKE_BIN" --build "$workload_dir" \
  --target rocket64-mmul rocket64-mmul-dump --parallel "$BUILD_JOBS"

elf="$workload_dir/rocket64-mmul.riscv"
dump="$workload_dir/rocket64-mmul.dump"

test -x "$sim"
test -s "$elf"
test -s "$dump"

if ! file "$elf" | grep -q 'ELF 64-bit.*RISC-V'; then
  echo "error: $elf is not a 64-bit RISC-V executable" >&2
  file "$elf" >&2
  exit 1
fi

for instruction in addiw divu mul sll sd ld; do
  if ! grep -Eq "[[:space:]]${instruction}[[:space:]]" "$dump"; then
    echo "error: $instruction was not found in $dump" >&2
    exit 1
  fi
done

step "Verilator Rocket build ready"
file "$sim"
file "$elf"
printf 'SystemVerilog collateral: %s\n' \
  "sims/verilator/generated-src/chipyard.harness.TestHarness.RocketConfig/gen-collateral"
printf 'Simulator: %s\nTest ELF: %s\n' "$sim" "$elf"
