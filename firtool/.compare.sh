#!/usr/bin/env bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source "$script_dir/.compare-common.sh"
source "$script_dir/.native-graph-common.sh"

comparison_root="$script_dir/benchmarks/rocket64"
build_root="$comparison_root/o2"
workload_dir="$build_root/workload"
elf="$workload_dir/rocket64-mmul.riscv"
comparison_title='Rocket64 RV64 matrix workload (ELF preload)'
# Only specialize the unmodified Rocket host models, not custom integrations.
export CPPHDL_ROCKET64_FAST_HOSTS=${ROCKET64_FAST_HOSTS:-1}
if [[ -n ${CPPHDL_EXTRA_INCLUDES:-}${CPPHDL_EXTRA_SOURCES:-}${CPPHDL_COMBINATIONAL_HOST:-} ]]; then
  CPPHDL_ROCKET64_FAST_HOSTS=0
fi
case $CPPHDL_ROCKET64_FAST_HOSTS in
  0) ;;
  1) comparison_title+=" (fast hosts)" ;;
  *) echo 'error: ROCKET64_FAST_HOSTS must be 0 or 1' >&2; exit 2 ;;
esac
rocket_native_config 1
if [[ ${ROCKET64_NATIVE_SCHEDULE:-auto} == legacy ]]; then comparison_title+=" (legacy schedule)"; fi
if [[ ${ROCKET64_NATIVE_PROFILE:-0} == 1 ]]; then comparison_title+=" (dispatch profiling enabled)"; fi
comparison_signature='ROCKET RV64 MMUL TEST PASSED: signature=0xe49d58d75696cd28'

comparison_setup() (
  source "$script_dir/.build_chipyard.sh"
  require_clean_enough_checkout
)

comparison_directory() {
  local name=$1
  if [[ $name == native-graph ]]; then
    rocket_native_config "$2"
    name=$rocket_native_variant
    if [[ $CPPHDL_ROCKET64_FAST_HOSTS == 1 ]]; then name+=-fast-hosts; fi
  fi
  printf '%s/threads-%s/%s\n' "$build_root" "$2" "$name"
}

comparison_has_build() {
  local backend=$1 threads=$2 dir
  dir=$(comparison_directory "$@")
  [[ -s "$elf" ]] || return 1
  if [[ $backend == verilator ]]; then
    [[ -x "$dir/simulator-chipyard.harness-RocketConfig" ]] &&
      grep -Eq "::threads\(\) const[[:space:]]*\{[[:space:]]*return ${threads};" "$dir/obj/VTestDriver.cpp"
  else
    [[ -x "$dir/cpphdl-rocket64-graph-sim" && $(native_graph_threads "$dir") == "$threads" ]] || return 1
    if [[ $CPPHDL_ROCKET64_FAST_HOSTS == 1 ]]; then
      grep -q '^// CPPHDL_ROCKET64_FAST_HOSTS$' "$(<"$dir/latest-success")/runner.cpp" || {
        echo 'error: rebuild cpphdl-graph-partitions for Rocket fast hosts or set ROCKET64_FAST_HOSTS=0' >&2
        return 1
      }
    fi
  fi
}

comparison_build() {
  local backend=$1 threads=$2 dir
  dir=$(comparison_directory "$@")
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
  local backend=$1 dir
  dir=$(comparison_directory "$1" "$2")
  if [[ $backend == verilator ]]; then
    RV64_PRELOAD=1 RV64_SIMULATOR="$dir/simulator-chipyard.harness-RocketConfig" RV64_TEST_LOG="$3" RV64_TIMING_FILE="$4" \
      "$script_dir/.run_rocket64_verilator.sh" "$elf"
  else
    CPPHDL_CONFIG=RocketConfig CPPHDL_BUILD_DIR="$dir" CPPHDL_TEST_LOG="$3" CPPHDL_TIMING_FILE="$4" \
      "$script_dir/.run_rocket64_cpphdl-native-graph.sh" "$elf"
  fi
}

compare_backends "$@"
