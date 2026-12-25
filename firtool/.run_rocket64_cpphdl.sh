#!/usr/bin/env bash
set -euo pipefail

product_root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
chipyard_root="$product_root/chipyard"
python3 "$product_root/check_versions.py" "$chipyard_root" --quiet
backend=${1:-plain}
config=${CPPHDL_CONFIG:-RocketConfig}
case "$backend" in
  plain)
    mode_root="$chipyard_root/cpphdl-build/$config/plain"
    target=cpphdl-rocket64-sim
    build_script=.build_rocket64_cpphdl.sh ;;
  optimize-combs)
    mode_root="$chipyard_root/cpphdl-build/$config"
    target=cpphdl-rocket64-optimized-sim
    build_script=.build_rocket64_cpphdl-optimize-combs.sh ;;
  native-graph)
    mode_root="$chipyard_root/cpphdl-build/$config/native-graph"
    target=cpphdl-rocket64-graph-sim
    build_script=.build_rocket64_cpphdl-native-graph.sh ;;
  *) echo "error: run backend must be plain, optimize-combs or native-graph" >&2; exit 2 ;;
esac
build_dir=${CPPHDL_BUILD_DIR:-"$mode_root/runtime"}
output_dir=${CPPHDL_OUTPUT_DIR:-"$mode_root/generated"}
sim="$build_dir/$target"
elf=${2:-"$chipyard_root/tests/build/rocket64-mmul.riscv"}
log=${CPPHDL_TEST_LOG:-"$mode_root/rocket64-mmul.log"}
expected='ROCKET RV64 MMUL TEST PASSED:'

[[ -x "$sim" ]] || {
  echo "error: missing $backend C++HDL Rocket simulator: $sim" >&2
  echo "run $product_root/$build_script first" >&2
  exit 1
}
if [[ "$backend" == optimize-combs ]]; then
optimized_source="$output_dir/TestHarness_optimized_combs.cpp"
[[ -s "$optimized_source" ]] || {
  echo "error: missing optimized comb schedule: $optimized_source" >&2
  exit 1
}
if grep -Eq -- '->_(work|assign)\(|\._(work|assign)\(' \
    "$output_dir"/TestHarness_optimized_combs*.cpp; then
  echo "error: optimized sources call _work or _assign" >&2
  exit 1
fi
fi
[[ -s "$elf" ]] || {
  echo "error: missing RV64 matrix executable: $elf" >&2
  echo "run $product_root/$build_script first" >&2
  exit 1
}

mkdir -p "$(dirname "$log")"
if [[ $backend == native-graph ]]; then
  source "$product_root/.native-graph-common.sh"
  # Direct runs need not repeat the build-time CPPHDL_OPTIMIZE_THREADS.
  if threads=$(native_graph_threads "$build_dir"); then
    native_graph_spin "$threads"
  fi
fi
wall_timeout=${CPPHDL_TIMEOUT:-3600s}
max_cycles=${CPPHDL_MAX_CYCLES:-100000000}

echo "Running $backend C++HDL Rocket matrix test"
echo "Wall timeout: $wall_timeout; simulation cycle limit: $max_cycles"
set +e
timer=()
if [[ -n ${CPPHDL_TIMING_FILE:-} ]]; then
  timer=(env LC_ALL=C /usr/bin/time -f '%e' -o "$CPPHDL_TIMING_FILE")
fi
"${timer[@]}" timeout "$wall_timeout" env \
  CPPHDL_MAX_CYCLES="$max_cycles" \
  CPPHDL_PROGRESS_CYCLES="${CPPHDL_PROGRESS_CYCLES:-0}" \
  "$sim" "$elf" </dev/null 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
set -e

if [[ $status -ne 0 ]]; then
  echo "error: C++HDL Rocket simulation exited with status $status" >&2
  exit "$status"
fi
if ! grep -Fq "$expected" "$log"; then
  echo "error: RV64 matrix PASS marker was not found in $log" >&2
  exit 1
fi

echo "C++HDL Rocket RV64 matrix validation PASS"
