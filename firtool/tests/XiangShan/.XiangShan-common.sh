#!/usr/bin/env bash
# Shared paths and tool settings for the XiangShan entry points.
test_root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
firtool_root=$(cd "$test_root/../.." && pwd -P)
cpphdl_root=$(cd "$firtool_root/.." && pwd -P)
xs_root="$test_root/XiangShan"
build_root="$test_root/build"
optimized_root="$build_root/o2"
sim_threads=${XIANGSHAN_THREADS:-1}
if [[ $sim_threads =~ ^[1-9][0-9]{0,2}$ ]] && ((sim_threads <= 256)); then
  if ((sim_threads > 1)); then
    optimized_root="$optimized_root/threads-$sim_threads"
  fi
else
  printf 'error: XIANGSHAN_THREADS must be between 1 and 256\n' >&2
  exit 2
fi
xs_commit=72090f4c350c870160342d3a899f4b466e2c0840
sdk=${CPPHDL_CIRCT_PREFIX:-"$build_root/tools/circt-sdk"}
stock_firtool=${XIANGSHAN_FIRTOOL:-"$sdk/bin/firtool"}
exporter=${CPPHDL_FIRTOOL:-"$build_root/tools/firtool-cpphdl/firtool-cpphdl"}
cpphdl_include=${CPPHDL_INCLUDE_DIR:-"$cpphdl_root/include"}
cpphdl_tool=${CPPHDL_TOOL:-"$cpphdl_root/build/cpphdl"}

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

native_ctrl_chunk_size=${XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE:-0}
if [[ ! $native_ctrl_chunk_size =~ ^(0|[1-9][0-9]{0,2})$ ]] || ((native_ctrl_chunk_size > 512)); then
  die "XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE must be between 0 and 512"
fi
native_graph_threads=${XIANGSHAN_THREADS:-${CPPHDL_OPTIMIZE_THREADS:-1}}
native_graph_variant=
if [[ ${XIANGSHAN_NATIVE_MEMOIZE_DELTAS:-1} == 1 && $native_ctrl_chunk_size == 0 ]]; then
  case "$native_graph_threads" in
    1) native_graph_variant=branchless ;;
    4)
      if [[ ${CPPHDL_BALANCE_LANES:-0} == 1 ]]; then
        native_graph_variant=branchless-balanced
      else
        native_graph_variant=branchless-compact
      fi
      ;;
  esac
fi

need() {
  local name
  for name in "$@"; do
    command -v "$name" >/dev/null || die "required tool not found: $name"
  done
}

positive_integer() {
  [[ $2 =~ ^[1-9][0-9]*$ ]] || die "$1 must be a positive integer"
}

has_static_cxx_runtime() {
  local dynamic
  [[ -x "$1" ]] || return 1
  dynamic=$(LC_ALL=C readelf -d "$1" 2>/dev/null) || return 1
  [[ $dynamic != *'Shared library: [libstdc++.so.'* &&
     $dynamic != *'Shared library: [libgcc_s.so.'* &&
     ( ${2:-} != verilator || $dynamic != *'Shared library: [libatomic.so.'* ) ]]
}

select_workload() {
  case "$1" in
    short)
      workload_base="$build_root/workload/rocket64-mmul-short"
      workload_dimensions="4x4, 1 round"
      expected='ROCKET RV64 MMUL TEST PASSED: signature=0xcd115837788ea493'
      ;;
    full)
      workload_base="$build_root/workload/rocket64-mmul"
      workload_dimensions="16x16, 8 rounds"
      expected='ROCKET RV64 MMUL TEST PASSED: signature=0xe49d58d75696cd28'
      ;;
    *) die "XIANGSHAN_WORKLOAD must be short or full" ;;
  esac
  image="$workload_base.bin"
}

backend_directory() {
  if [[ $1 == native-graph && $native_ctrl_chunk_size != 0 ]]; then
    printf '%s\n' "$optimized_root/native-graph-ctrl-$native_ctrl_chunk_size"
  elif [[ $1 == native-graph && -n $native_graph_variant ]]; then
    local native_root="$build_root/o2"
    if [[ $native_graph_threads == 4 ]]; then
      native_root+="/threads-4"
    fi
    printf '%s\n' "$native_root/native-graph-$native_graph_variant"
  elif [[ $1 == native-graph && $sim_threads != 1 ]]; then
    printf '%s\n' "$optimized_root/native-graph-optimized"
  else
    printf '%s\n' "$optimized_root/$1"
  fi
}

simulator_path() {
  case "$1" in
    verilator) printf '%s\n' "$optimized_root/verilator/emu" ;;
    plain|optimize-combs|native-graph) printf '%s\n' "$(backend_directory "$1")/cpphdl-XiangShan-sim" ;;
    *) die "unknown XiangShan backend: $1" ;;
  esac
}
