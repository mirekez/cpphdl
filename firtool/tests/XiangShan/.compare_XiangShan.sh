#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

runs=${XIANGSHAN_RUNS:-3}
positive_integer XIANGSHAN_RUNS "$runs"
export XIANGSHAN_WORKLOAD=${XIANGSHAN_WORKLOAD:-short}
select_workload "$XIANGSHAN_WORKLOAD"
[[ -s "$image" ]] || die "missing RV64 image at $image (run .build_XiangShan_workload.sh)"
backends=("$@")
if (( $# == 0 )); then
  backends=(verilator plain)
fi

mkdir -p "$build_root/logs"
exec {build_lock}<>"$build_root/build.lock"
flock -s "$build_lock"
exec {workload_lock}<>"$build_root/workload/build.lock"
flock -s "$workload_lock"

declare -A selected=()
for backend in "${backends[@]}"; do
  [[ -x $(simulator_path "$backend") ]] || die "build the $backend simulator first"
  [[ ! ${selected[$backend]+set} ]] || die "duplicate backend: $backend"
  selected[$backend]=1
done
[[ ${selected[verilator]+set} && ${#backends[@]} -ge 2 ]] ||
  die "select verilator and at least one C++HDL backend"

results=$(mktemp -d "$build_root/logs/compare.XXXXXX")
for ((run = 1; run <= runs; ++run)); do
  for backend in "${backends[@]}"; do
    XIANGSHAN_TEST_LOG="$results/$backend.$run.log" \
    XIANGSHAN_TIMING_FILE="$results/$backend.$run.seconds" \
      "$test_root/.run_XiangShan.sh" "$backend" "$image"
  done
done
python3 - "$results" "$runs" "$workload_dimensions" "${backends[@]}" <<'PY' | tee "$results/summary.txt"
from pathlib import Path
from statistics import median
import sys

directory = Path(sys.argv[1])
runs = int(sys.argv[2])
dimensions = sys.argv[3]
backends = sys.argv[4:]
medians = {
    backend: median(float((directory / f"{backend}.{run}.seconds").read_text())
                    for run in range(1, runs + 1))
    for backend in backends
}
print(f"XiangShan RV64 matrix workload ({dimensions}), -O2, {runs} runs per backend")
print(f"{'Backend':<20} {'Median seconds':>15} {'Verilator / backend':>22}")
for backend, seconds in medians.items():
    speedup = f"{medians['verilator'] / seconds:.2f}x" if seconds else "below timer resolution"
    print(f"{backend:<20} {seconds:15.2f} {speedup:>22}")
print(f"Run logs and timings: {directory}")
PY
