#!/usr/bin/env bash
rocket_graph_tools() {
  local firtool=$1 converter=$2 include=$3 bin partition source
  bin=$(dirname -- "$converter")
  partition=${CPPHDL_GRAPH_PARTITION_TOOL:-"$bin/cpphdl-graph-partitions"}
  source=${CPPHDL_GRAPH_LINK_SOURCE:-"$include/../tools/cpphdl-graph-link.cpp"}
  if [[ ! -f "$source" ]]; then
    echo "error: missing graph linker source: $source (set CPPHDL_GRAPH_LINK_SOURCE)" >&2
    return 1
  fi

  # Older build trees predate the C++ partitioner. Only update our own build.
  if [[ -z ${CPPHDL_GRAPH_PARTITION_TOOL:-} && "$bin" -ef "$firtool/../build" &&
        -f "$bin/CMakeCache.txt" && ( ! -e "$partition" || "$firtool/GraphPartitions.cpp" -nt "$partition" ) ]]; then
    local cmake=${CMAKE:-cmake}
    echo "Preparing Rocket graph partitioner: $partition"
    if [[ ! -e "$partition" ]]; then
      "$cmake" -S "$firtool/.." -B "$bin" || return 1
    fi
    "$cmake" --build "$bin" --target cpphdl-graph-partitions || return 1
  fi
  if [[ ! -f "$partition" || ! -x "$partition" ]]; then
    echo "error: missing or non-executable graph partitioner: $partition" >&2
    echo "Build cpphdl-graph-partitions or set CPPHDL_GRAPH_PARTITION_TOOL to its executable." >&2
    return 1
  fi
  export CPPHDL_GRAPH_PARTITION_TOOL="$partition" CPPHDL_GRAPH_LINK_SOURCE="$source"
}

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
