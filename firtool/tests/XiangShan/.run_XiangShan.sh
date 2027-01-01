#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

backend=${1:?usage: .run_XiangShan.sh BACKEND [IMAGE]}
(( $# <= 2 )) || die "expected BACKEND and an optional raw RV64 image"
sim=$(simulator_path "$backend")
workload=${XIANGSHAN_WORKLOAD:-short}
if [[ -z ${XIANGSHAN_WORKLOAD:-} && $# == 2 &&
      ${2##*/} != rocket64-mmul-short.bin ]]; then
  workload=full
fi
select_workload "$workload"
image=${2:-"$image"}
[[ -x "$sim" ]] || die "missing $backend simulator at $sim (run .build_XiangShan.sh $backend)"
[[ -s "$image" ]] || die "missing RV64 image at $image (run .build_XiangShan_workload.sh)"
image=$(realpath "$image")
cycles=${XIANGSHAN_MAX_CYCLES:-100000000}
positive_integer XIANGSHAN_MAX_CYCLES "$cycles"
timeout=${XIANGSHAN_TIMEOUT:-7200s}
log=${XIANGSHAN_TEST_LOG:-"$build_root/logs/$backend.log"}
mkdir -p "$(dirname "$log")"
timing=${XIANGSHAN_TIMING_FILE:-"$log.seconds"}
args=()
case "$backend" in
  verilator)
    args=(--image "$image" --no-diff --no-snapshot -s 1 -C "$cycles" --ram-size 128MB)
    ;;
  *)
    export CPPHDL_MAX_CYCLES="$cycles"
    if [[ $backend == native-graph ]]; then
      source "$firtool_root/.native-graph-common.sh"
      native_graph_spin "$native_graph_threads"
      if [[ ${XIANGSHAN_NATIVE_PIN:-0} == 1 || ${XIANGSHAN_NATIVE_STATS:-0} == 1 ]]; then
        info=$("$sim" --build-info) || die "cannot query native simulator: $sim"
        [[ $info == *"XiangShan runtime options: XIANGSHAN_NATIVE_PIN XIANGSHAN_NATIVE_STATS"* ]] ||
          die "outdated simulator: $sim does not support pinning and statistics. Refresh the cached harness:
  python3 prepare_model.py graph-hosts \"${sim%/*}/partitions\" --generated \"$build_root/generated\"
  cmake --build \"${sim%/*}\" --target cpphdl-XiangShan-sim"
      fi
    fi
    args=("$image")
    ;;
esac
export NOOP_HOME="$xs_root"

printf 'Running XiangShan %s with RAM preloaded from %s\n' "$backend" "$image"
if ! LC_ALL=C /usr/bin/time -f '%e' -o "$timing" \
    timeout "$timeout" "$sim" "${args[@]}" </dev/null 2>&1 | tee "$log"; then
  die "XiangShan $backend simulation failed (see $log)"
fi
grep -Fxq "$expected" "$log" || die "matrix signature missing in $log"
grep -Fq 'HIT GOOD TRAP' "$log" || die "XiangShan did not report a good trap in $log"
printf 'XiangShan %s PASS (%ss)\n' "$backend" "$(<"$timing")"
