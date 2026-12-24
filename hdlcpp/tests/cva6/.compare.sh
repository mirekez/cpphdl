#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$SCRIPT_DIR/build.sh"

comparison_table() {
    gawk -F '\t' '
        BEGIN { printf "\n%-36s %14s %12s %14s %9s %9s %s\n", "Backend", "Compilation(s)", "Build", "Execution(s)", "Cycles", "Commits", "Speedup / Result" }
        NR>1 { printf "%-36s %14s %12s %14s %9s %9s %s\n", $1,$2,$3,$4,$5,$6,($8=="-" ? $7 : $8 "x " $7) }
    ' "$1"
}

build_measurement() {
    local mode=$1 signature seconds state
    BUILD_SECONDS=unmeasured BUILD_STATE=cached
    if [[ -f "$ROOT/stamps/$mode.time" ]]; then
        IFS=$'\t' read -r signature seconds state < "$ROOT/stamps/$mode.time"
        if [[ "$signature" == "$(head -1 "$ROOT/stamps/$mode")" ]]; then
            BUILD_SECONDS=$seconds BUILD_STATE=$state
        fi
    fi
}

compare() {
    local all=0 eight=0 include_sixteen=0 argument
    export CVA6_REBUILD=1 OBJCACHE=
    for argument in "$@"; do
        case "$argument" in
            --help)
                echo 'Usage: .compare.sh [--all | --8threads] [--16_threads]'
                echo 'Clone the local CVA6 checkout, then compare Verilator and native graph with one, four and eight threads.'
                echo '--all also tests optimize-combs and default C++HDL.'
                echo '--8threads compares only the eight-thread simulators.'
                echo '--16_threads adds the 16-thread pair to the BENCH_THREADS selection.'
                echo 'Every comparison rebuilds the workload, conversion and simulators.'
                echo 'Compilation includes lowering and linking. Execution measures the simulator work loop.'
                return ;;
            --rebuild) ;;
            --all) all=1 ;;
            --8threads) eight=1 ;;
            --16_threads) include_sixteen=1 ;;
            *) die 'usage: .compare.sh [--all | --8threads] [--16_threads]' ;;
        esac
    done
    ((!all || !eight)) || die '--all and --8threads cannot be combined'
    simulator_backends "$all" "$eight" "$include_sixteen"
    initialize
    exec 9> "$ROOT/.lock"
    flock -n 9 || die "another CVA6 build/run owns $ROOT"
    local reference=${benchmark_modes[0]} report="$ROOT/comparison.tsv"
    if [[ "$reference" != verilator ]]; then report="$ROOT/comparison-${reference##*-}.tsv"; fi
    printf 'backend\tcompilation_seconds\tbuild\texecution_seconds\tcycles\tcommits\tvalidation\tspeedup_vs_verilator\n' > "$report"
    printf 'BENCH_REPORT %s\n' "$report"
    prepare "$reference"
    build_model hdlcpp
    build_measurement hdlcpp
    printf 'Shared SV-to-C++ conversion: %s s (%s).\n' "$BUILD_SECONDS" "$BUILD_STATE" | tee "$ROOT/conversion-time.txt"
    printf 'hdlcpp\t%s\t%s\t-\t-\t-\tCONVERTED\t-\n' "$BUILD_SECONDS" "$BUILD_STATE" >> "$report"
    local mode seconds cycles commits speedup baseline
    local -A references=()
    for mode in "${benchmark_modes[@]}"; do
        if [[ "$mode" != "$reference" ]]; then build_model "$mode"; fi
        build_measurement "$mode"
        run_model "$mode"
        read -r _ seconds _ cycles _ commits _ < "$ROOT/runs/$mode/result.txt"
        if [[ "$mode" == verilator* ]]; then references[$mode]=$seconds; fi
        baseline=verilator
        if [[ "$mode" == *-*threads ]]; then baseline="verilator-${mode##*-}"; fi
        baseline=${references[$baseline]}
        speedup=$(awk -v reference="$baseline" -v elapsed="$seconds" 'BEGIN {printf "%.3f", reference/elapsed}')
        printf '%s\t%s\t%s\t%s\t%s\t%s\tPASS\t%s\n' "$mode" "$BUILD_SECONDS" "$BUILD_STATE" "$seconds" "$cycles" "$commits" "$speedup" >> "$report"
    done
    comparison_table "$report"
    echo 'All modes used the same ELF, returned checksum 0xe33a45c5 and matched the ordered integer commit trace.'
    echo 'Verilator retains trace formatting in its timed run. C++HDL collects commits in a separate validation run.'
    echo "Report: $report"
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then compare "$@"; fi
