#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"
source "$firtool_root/.compare-common.sh"

comparison_root="$build_root/logs"
comparison_default_runs=${XIANGSHAN_RUNS:-1}
comparison_check_cycles=1
export XIANGSHAN_WORKLOAD=${XIANGSHAN_WORKLOAD:-full}

comparison_setup() {
  need readelf
  case ${XIANGSHAN_NATIVE_MEMOIZE_DELTAS:-1} in
    0) native_cache=off ;;
    1) native_cache=on ;;
    *) die "XIANGSHAN_NATIVE_MEMOIZE_DELTAS must be 0 or 1" ;;
  esac
  select_workload "$XIANGSHAN_WORKLOAD"
  comparison_title="XiangShan RV64 matrix workload ($workload_dimensions, raw RAM preload)"
  if [[ $native_schedule == legacy ]]; then comparison_title+=" (legacy schedule)"; fi
  if ((native_profile)); then comparison_title+=" (dispatch profiling enabled)"; fi
  if ((native_ctrl_chunk_size)); then
    comparison_title+=" with native ctrlBlock chunks of up to $native_ctrl_chunk_size nodes"
  fi
  comparison_signature="$expected"
  if [[ ! -s "$image" ]]; then
    "$test_root/.build_XiangShan_workload.sh"
  fi
}

comparison_has_build() (
  export XIANGSHAN_THREADS=$2
  source "$test_root/.XiangShan-common.sh"
  sim=$(simulator_path "$1")
  has_static_cxx_runtime "$sim" "$1" || exit 1
  if [[ $1 == verilator ]]; then
    grep -Eq "::threads\(\) const[[:space:]]*\{[[:space:]]*return ${sim_threads};" \
      "$optimized_root/verilator/obj/VSimTop.cpp"
  else
    [[ ! "$test_root/prepare_model.py" -nt "$sim" ]] || exit 1
    info=$("$sim" --build-info 2>/dev/null) || exit 1
    [[ $info == "XiangShan native graph: threads=$sim_threads delta-memoization=$native_cache write-tracking=$native_cache owned-memories=$native_cache active-hosts="* ]]
  fi
)

comparison_build() {
  local script=.build_XiangShan_verilator.sh
  if [[ $1 == native-graph ]]; then script=.build_XiangShan_cpphdl-native-graph.sh; fi
  XIANGSHAN_THREADS="$2" "$test_root/$script" || return
  comparison_has_build "$1" "$2" || {
    echo "error: XiangShan $1 did not emit a simulator with the requested $2-thread configuration" >&2
    return 1
  }
}

comparison_lock_builds() {
  exec {build_lock}<>"$build_root/build.lock"
  flock -s "$build_lock"
  exec {workload_lock}<>"$build_root/workload/build.lock"
  flock -s "$workload_lock"
}

comparison_run() {
  local script=.run_XiangShan_verilator.sh
  if [[ $1 == native-graph ]]; then script=.run_XiangShan_cpphdl-native-graph.sh; fi
  XIANGSHAN_THREADS="$2" XIANGSHAN_TEST_LOG="$3" XIANGSHAN_TIMING_FILE="$4" \
    "$test_root/$script" "$image"
}

compare_backends "$@"
