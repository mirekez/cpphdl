#!/usr/bin/env bash
# Keep simulator builds, comparisons and report rows in the same order.
benchmark_select_threads() {
    local selected=${1-${BENCH_THREADS:-}}
    case "$selected" in
        '') benchmark_threads=(1 4 8) ;;
        1|4|8) benchmark_threads=("$selected") ;;
        *) echo 'BENCH_THREADS must be 1, 4 or 8' >&2; return 2 ;;
    esac
    if [[ ${2:-0} == 1 ]]; then
        benchmark_threads+=(16)
    fi
}

benchmark_simulators() {
    local count suffix
    benchmark_select_threads "$@" || return
    benchmark_modes=()
    for count in "${benchmark_threads[@]}"; do
        suffix=
        if [[ "$count" != 1 ]]; then suffix="-${count}threads"; fi
        benchmark_modes+=("verilator$suffix" "cpphdl-native-graph$suffix")
    done
}
