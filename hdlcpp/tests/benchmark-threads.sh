#!/usr/bin/env bash
# Keep simulator builds, comparisons and report rows in the same order.
benchmark_defaults() {
    benchmark_counts=(1 4 8)
    if [[ $1 == vexriscv ]]; then benchmark_counts=(1 2 4 8); fi
}
benchmark_defaults ''
benchmark_select_threads() {
    local selected=${1-${BENCH_THREADS:-}}
    if [[ -z $selected ]]; then
        benchmark_threads=("${benchmark_counts[@]}")
    elif [[ $selected =~ ^[0-9]+$ && " ${benchmark_counts[*]} " == *" $selected "* ]]; then
        benchmark_threads=("$selected")
    else
        echo "BENCH_THREADS must be one of: ${benchmark_counts[*]}" >&2
        return 2
    fi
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
