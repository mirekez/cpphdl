#!/usr/bin/env bash
native_graph_threads() {
  local attempt threads
  [[ -s "$1/latest-success" ]] || return 1
  attempt=$(<"$1/latest-success")
  [[ -s "$attempt/model.h" ]] || return 1
  threads=$(sed -n 's/.*__cpphdl_thread_count = \([0-9]*\);/\1/p' "$attempt/model.h") || return
  printf '%s\n' "${threads:-1}"
}

# Busy waiters can prevent the last worker from reaching the barrier.
native_graph_spin() {
  local threads=$1 cpus
  if [[ ! -v CPPHDL_NATIVE_SPIN && ! -v CPPHDL_NATIVE_SPIN_LIMIT ]] &&
      cpus=$(nproc) && ((threads > cpus)); then
    export CPPHDL_NATIVE_SPIN=64
    printf 'Native graph: %s threads on %s CPUs, limiting spin to %s\n' \
      "$threads" "$cpus" "$CPPHDL_NATIVE_SPIN"
  fi
}

# Keep Rocket's original benchmark directories available for A/B runs.
rocket_native_config() {
  local threads=$1
  rocket_native_variant=native-graph
  rocket_graph_options=()
  case ${ROCKET64_NATIVE_SCHEDULE:-auto} in
    auto)
      rocket_native_variant+=-branchless
      rocket_graph_options=(--memoize-deltas --owned-memories --branchless-chunk-deltas)
      if ((threads > 1)); then
        rocket_native_variant+=-scoped
        rocket_graph_options+=(--scope-tasks --no-host-overlap)
      fi ;;
    legacy) ;;
    *) echo 'error: ROCKET64_NATIVE_SCHEDULE must be auto or legacy' >&2; return 2 ;;
  esac
  case ${CPPHDL_BALANCE_LANES-0} in
    0) ;;
    1) rocket_native_variant+=-balanced ;;
    *) echo 'error: CPPHDL_BALANCE_LANES must be 0 or 1' >&2; return 2 ;;
  esac
  case ${ROCKET64_NATIVE_PROFILE:-0} in
    0) ;;
    1) rocket_native_variant+=-profile ;;
    *) echo 'error: ROCKET64_NATIVE_PROFILE must be 0 or 1' >&2; return 2 ;;
  esac
}
