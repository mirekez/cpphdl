#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source "$script_dir/.compare-common.sh"

comparison_root="$script_dir/benchmarks/rocket64"
build_root="$comparison_root/o2"
workload_dir="$build_root/workload"
elf="$workload_dir/rocket64-mmul.riscv"
comparison_title='Rocket64 RV64 matrix workload (ELF preload)'
comparison_signature='ROCKET RV64 MMUL TEST PASSED: signature=0xe49d58d75696cd28'

comparison_setup() (
  source "$script_dir/.build_chipyard.sh"
  require_clean_enough_checkout
)

comparison_has_build() {
  local backend=$1 threads=$2 dir="$build_root/threads-$2/$1" attempt actual
  [[ -s "$elf" ]] || return 1
  if [[ $backend == verilator ]]; then
    [[ -x "$dir/simulator-chipyard.harness-RocketConfig" ]] &&
      grep -Eq "::threads\(\) const[[:space:]]*\{[[:space:]]*return ${threads};" "$dir/obj/VTestDriver.cpp"
  else
    [[ -x "$dir/cpphdl-rocket64-graph-sim" && -s "$dir/latest-success" ]] || return 1
    attempt=$(<"$dir/latest-success")
    [[ -s "$attempt/model.h" ]] || return 1
    actual=$(sed -n 's/.*__cpphdl_thread_count = \([0-9]*\);/\1/p' "$attempt/model.h")
    [[ ${actual:-1} == "$threads" ]]
  fi
}

comparison_build() {
  local backend=$1 threads=$2 dir="$build_root/threads-$2/$1"
  if [[ $backend == verilator ]]; then
    RV64_THREADS="$threads" RV64_VERILATOR_BUILD_DIR="$dir" RV64_WORKLOAD_DIR="$workload_dir" \
      "$script_dir/.build_rocket64_verilator.sh"
  else
    [[ -s "$elf" ]] || { echo 'error: build the shared Rocket64 workload first' >&2; return 1; }
    CPPHDL_CONFIG=RocketConfig CPPHDL_OPT_LEVEL=-O2 CPPHDL_OPTIMIZE_THREADS="$threads" \
      CPPHDL_BUILD_DIR="$dir" CPPHDL_OUTPUT_DIR="$build_root/generated" CPPHDL_REGENERATE=0 \
      "$script_dir/.build_rocket64_cpphdl-native-graph.sh" "$elf" || return
    comparison_has_build "$backend" "$threads" || {
      echo "error: Rocket native graph did not emit a $threads-thread simulator" >&2
      return 1
    }
  fi
}

comparison_lock_builds() { :; }

comparison_run() {
  local backend=$1 dir="$build_root/threads-$2/$1"
  if [[ $backend == verilator ]]; then
    RV64_PRELOAD=1 RV64_SIMULATOR="$dir/simulator-chipyard.harness-RocketConfig" RV64_TEST_LOG="$3" RV64_TIMING_FILE="$4" \
      "$script_dir/.run_rocket64_verilator.sh" "$elf"
  else
    CPPHDL_CONFIG=RocketConfig CPPHDL_BUILD_DIR="$dir" CPPHDL_TEST_LOG="$3" CPPHDL_TIMING_FILE="$4" \
      "$script_dir/.run_rocket64_cpphdl-native-graph.sh" "$elf"
  fi
}

compare_backends "$@"
