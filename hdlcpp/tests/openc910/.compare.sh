#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$SCRIPT_DIR/build.sh"
export OPENC910_REBUILD=1 OBJCACHE=
eight=0
include_sixteen=0
for argument; do
    case "$argument" in
        --help)
            printf '%s\n' 'Usage: .compare.sh [--8threads] [--16_threads]' \
                'Compare the one-, four- and eight-thread simulators, or select just the eight-thread pair.' \
                '--16_threads adds the 16-thread pair to the BENCH_THREADS selection.' \
                'Every comparison rebuilds the workload, conversion and simulators.'
            exit 0 ;;
        --8threads) eight=1 ;;
        --16_threads) include_sixteen=1 ;;
        *) die 'usage: .compare.sh [--8threads] [--16_threads]' ;;
    esac
done
initialize
exec 9> "$ROOT/.lock"
flock -n 9 || die 'another OpenC910 build/run owns this work root'
results="$ROOT/comparison.tsv"
openc910_backends "$eight" "$include_sixteen"
if [[ ${benchmark_modes[0]} != verilator ]]; then results="$ROOT/comparison-${benchmark_modes[0]##*-}.tsv"; fi
printf 'Backend\tBuild seconds\tRun seconds\tCycles\tCommits\tValidation\tSpeedup\n' > "$results"
printf 'BENCH_REPORT %s\n' "$results"
prepare
failed=0
declare -A references=()
for mode in "${benchmark_modes[@]}"; do
    # Separate shells keep errexit effective inside every build and check.
    # FD 9 remains held by this comparison; children do not reacquire it.
    started=$EPOCHREALTIME
    if ! bash "$SCRIPT_DIR/build.sh" compare-build "$mode"; then
        elapsed=$(gawk -v start="$started" -v end="$EPOCHREALTIME" 'BEGIN {printf "%.6f",end-start}')
        printf '%s\t%s\t-\t-\t-\tBUILD FAILED\t-\n' "$mode" "$elapsed" >> "$results"
        failed=1
        continue
    fi
    build_seconds=$(cat "$ROOT/stamps/$mode.time")
    if [[ "$mode" == hdlcpp ]]; then
        printf '%s\t%s\t-\t-\t-\tCONVERTED\t-\n' "$mode" "$build_seconds" >> "$results"
        continue
    fi
    reference_mode=${benchmark_modes[0]}
    if [[ "$mode" == *-8threads || "$mode" == *-16threads ]]; then reference_mode="verilator-${mode##*-}"; fi
    if [[ "$mode" != "$reference_mode" && -z ${references[$reference_mode]:-} ]]; then
        printf '%s\t%s\t-\t-\t-\tNO VALIDATED REFERENCE\t-\n' "$mode" "$build_seconds" >> "$results"
        failed=1
        continue
    fi
    if bash "$SCRIPT_DIR/build.sh" compare-run "$mode"; then
        read -r cycles commits run_seconds < <(awk -F '[ =]+' '/^OPENC910_BENCH / {print $3, $5, $7}' "$ROOT/logs/run-$mode.log")
        if [[ "$mode" == verilator* ]]; then references[$mode]=$run_seconds; fi
        if [[ "$mode" == *-4threads ]]; then reference_mode=verilator-4threads; fi
        baseline=${references[$reference_mode]:-}
        speedup=$(awk -v base="$baseline" -v run="$run_seconds" '
            BEGIN {if (base>0 && run>0) printf "%.3fx", base/run; else print "-"}')
        printf '%s\t%s\t%s\t%s\t%s\tPASS\t%s\n' "$mode" "$build_seconds" "$run_seconds" "$cycles" "$commits" "$speedup" >> "$results"
    else
        printf '%s\t%s\t-\t-\t-\tRUN/VALIDATION FAILED\t-\n' "$mode" "$build_seconds" >> "$results"
        failed=1
    fi
done
if command -v column >/dev/null; then
    column -t -s $'\t' "$results"
else
    cat "$results"
fi
printf 'Report: %s\n' "$results"
exit "$failed"
