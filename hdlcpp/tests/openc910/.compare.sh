#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$SCRIPT_DIR/build.sh"
eight=0
for argument; do
    case "$argument" in
        --help)
            printf '%s\n' 'Usage: .compare.sh [--8threads]' \
                'Compare the one- and four-thread simulators, or select the eight-thread pair.'
            exit 0 ;;
        --8threads) eight=1 ;;
        *) die 'usage: .compare.sh [--8threads]' ;;
    esac
done
initialize
((eight)) || [[ -f "$ROOT/prepared" ]] || die 'run .build_openc910.sh first'
exec 9> "$ROOT/.lock"
flock -n 9 || die 'another OpenC910 build/run owns this work root'
if [[ ! -f "$ROOT/prepared" ]] || ! workload_ready; then prepare; fi
results="$ROOT/comparison.tsv"
reference_mode=verilator
modes=(verilator verilator-4threads hdlcpp cpphdl-native-graph cpphdl-native-graph-4threads)
if ((eight)); then
    results="$ROOT/comparison-8threads.tsv"
    reference_mode=verilator-8threads
    modes=(verilator-8threads hdlcpp cpphdl-native-graph-8threads)
fi
printf 'Backend\tBuild seconds\tRun seconds\tCycles\tCommits\tValidation\tSpeedup\n' > "$results"
failed=0
reference=
reference4=
for mode in "${modes[@]}"; do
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
    if [[ "$mode" != "$reference_mode" && -z "$reference" ]]; then
        printf '%s\t%s\t-\t-\t-\tNO VALIDATED REFERENCE\t-\n' "$mode" "$build_seconds" >> "$results"
        failed=1
        continue
    fi
    if bash "$SCRIPT_DIR/build.sh" compare-run "$mode"; then
        read -r cycles commits run_seconds < <(awk -F '[ =]+' '/^OPENC910_BENCH / {print $3, $5, $7}' "$ROOT/logs/run-$mode.log")
        case "$mode" in
            "$reference_mode") reference=$run_seconds ;;
            verilator-4threads) reference4=$run_seconds ;;
        esac
        baseline=$reference
        [[ "$mode" != *4threads ]] || baseline=$reference4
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
