#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

mode=${1:?C++HDL backend required}
generated=${2:?generated model directory required}
mode_root=$(backend_directory "$mode")
build_jobs=${CPPHDL_BUILD_JOBS:-1}
[[ -f "$cpphdl_include/cpphdl.h" ]] || die "cpphdl.h not found in $cpphdl_include"
mkdir -p "$mode_root"

case "$mode" in
  plain)
    sources="$generated"
    ;;
  optimize-combs)
    sources="$mode_root/schedule"
    mkdir -p "$sources"
    threads=${XIANGSHAN_THREADS:-${CPPHDL_OPTIMIZE_THREADS:-1}}
    positive_integer CPPHDL_OPTIMIZE_THREADS "$threads"
    printf '\n==> Schedule XiangShan C++HDL combinational logic\n'
    "$cpphdl_tool" --optimize-combs SimTop --optimize-threads "$threads" \
      --generated-dir="$sources" "$generated"/*.cpp -- \
      -std=c++23 -I"$generated" -I"$cpphdl_include" -I"$test_root/runtime" \
      2>&1 | tee "$mode_root/optimize.log"
    [[ -s "$sources/SimTop_optimized_combs.cpp" ]] || die "missing optimized XiangShan schedule"
    ;;
  native-graph)
    sources="$mode_root/partitions"
    partitions="$build_root/o2/native-graph/partitions"
    jobs=${CPPHDL_GRAPH_JOBS:-1}
    threads=$native_graph_threads
    positive_integer CPPHDL_GRAPH_JOBS "$jobs"
    positive_integer CPPHDL_OPTIMIZE_THREADS "$threads"
    case "${XIANGSHAN_NATIVE_MEMOIZE_DELTAS:-1}" in
      0) graph_options=(--no-memoize-deltas) ;;
      # The harness accesses graph storage exclusively through its ports.
      1) graph_options=(--memoize-deltas --owned-memories) ;;
      *) die "XIANGSHAN_NATIVE_MEMOIZE_DELTAS must be 0 or 1" ;;
    esac
    graph_options+=("${native_schedule_options[@]}")
    if ((native_ctrl_chunk_size)); then
      [[ ${XIANGSHAN_NATIVE_MEMOIZE_DELTAS:-1} == 1 ]] ||
        die "XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE requires delta memoization"
      ctrl_scope=top.inst_l_soc.inst_core_with_l2.inst_core.inst_backend.inst_inner_ctrlBlock
      graph_options+=("--scope-chunk-size=$ctrl_scope:$native_ctrl_chunk_size")
    fi
    cxx=${CPPHDL_GRAPH_CXX:-${CXX:-c++}}
    printf '\n==> Lower XiangShan C++HDL modules to native graph partitions\n'
    (
      stack=$(ulimit -S -s)
      if [[ $stack != unlimited ]] && (( stack < 32768 )); then
        ulimit -S -s 32768 2>/dev/null || ulimit -S -s "$(ulimit -H -s)"
      fi
      partition_tool=${CPPHDL_GRAPH_PARTITION_TOOL:-"$(dirname "$cpphdl_tool")/cpphdl-graph-partitions"}
      [[ -x "$partition_tool" ]] || die "missing graph partitioner: $partition_tool"
      "$partition_tool" --top SimTop \
        --source "$generated" --output "$partitions" --cpphdl "$cpphdl_tool" \
        --include "$cpphdl_include" --jobs "$jobs"
    ) 2>&1 | tee "$mode_root/partitions.log"
    if [[ "$sources" != "$partitions" ]]; then
      mkdir -p "$sources"
      cp "$partitions/hosts.json" "$sources/hosts.json"
    fi
    linker="$mode_root/graph-link"
    if ! has_static_cxx_runtime "$linker" || [[ "$cpphdl_root/tools/cpphdl-graph-link.cpp" -nt "$linker" ||
          "$cpphdl_include/cpphdl_graph.h" -nt "$linker" ||
          "$cpphdl_include/cpphdl_graph_native.h" -nt "$linker" ]]; then
      "$cxx" -std=c++23 -O2 -static-libstdc++ -static-libgcc -I"$cpphdl_include" \
        "$cpphdl_root/tools/cpphdl-graph-link.cpp" -o "$linker"
    fi
    # Bound each translation unit of the full-chip model independently.
    rm -f -- "$sources"/model.part.*.cpp
    printf 'Native graph: %s threads, %s (profile=%s)\n' "$threads" "${graph_options[*]}" "$native_profile"
    "$linker" "$partitions/link.plan" "$sources/model.h" 512 "$threads" 16 "${graph_options[@]}"
    if [[ $threads != 1 ]]; then
      grep -Fq "__cpphdl_thread_count = $threads;" "$sources/model.h" ||
        die "XiangShan native graph did not emit $threads simulation threads"
    fi
    python3 "$test_root/prepare_model.py" graph-hosts "$sources" --generated "$generated"
    ;;
  *) die "unknown C++HDL backend: $mode" ;;
esac

cxx=${CXX:-c++}
cache="$mode_root/CMakeCache.txt"
generator=()
build_options=()
if [[ -f "$cache" ]]; then
  cached_cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$cache")
  if [[ -n "$cached_cxx" && "$cached_cxx" != "$cxx" ]]; then
    generator=(-G "$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$cache")")
    # Reconfigure explicitly so CMake keeps the backend and generated source paths.
    rm -- "$cache"
    build_options=(--clean-first)
  fi
fi
printf '\n==> Compile the %s XiangShan simulator with %s -O2\n' "$mode" "$cxx"
cmake -S "$test_root/runtime" -B "$mode_root" -DCMAKE_BUILD_TYPE=Release \
  "${generator[@]}" -DCMAKE_CXX_COMPILER="$cxx" \
  -DBACKEND="$mode" -DGENERATED_DIR="$generated" -DBACKEND_SOURCE_DIR="$sources" \
  -DCPPHDL_INCLUDE_DIR="$cpphdl_include" -DXIANGSHAN_NATIVE_PROFILE="$native_profile"
cmake --build "$mode_root" --target cpphdl-XiangShan-sim --parallel "$build_jobs" \
  "${build_options[@]}" \
  2>&1 | tee "$mode_root/compile.log"
if [[ $mode == native-graph ]]; then
  "$mode_root/cpphdl-XiangShan-sim" --build-info
fi
