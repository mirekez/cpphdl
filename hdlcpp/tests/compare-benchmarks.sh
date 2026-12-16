#!/usr/bin/env bash
set -euo pipefail

test_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [[ ${1:-} == --help ]]; then
    printf '%s\n' 'Compare OpenTitan Ibex, VeeR EH2, Vortex and SERV at one, four and eight threads and print a combined report.'
    printf '%s\n' 'Use --earlgrey to run the full Earl Grey AES test for the OpenTitan comparison.'
    printf '%s\n' 'Use --8threads to run all six matrix-multiply comparisons at eight threads.'
    printf '%s\n' 'Use BENCH_THREADS, BENCH_CPUS, BENCH_JOBS, BENCH_WORK_ROOT and the individual tool overrides.'
    exit 0
fi
if [[ $# == 1 && $1 == --8threads ]]; then
    failed=0
    for fixture in cva6 openc910 opentitan veer-eh2 vortex serv; do
        "$test_dir/$fixture/.compare.sh" --8threads || failed=1
    done
    exit "$failed"
fi
opentitan_args=()
opentitan_label=opentitan-ibex
if [[ ${1:-} == --earlgrey ]]; then
    opentitan_args=(--earlgrey)
    opentitan_label=opentitan-earlgrey
    shift
fi
if (( $# != 0 )); then
    printf '%s\n' 'Usage compare-benchmarks.sh [--earlgrey|--8threads|--help]' >&2
    exit 2
fi

work=$(realpath -m "${BENCH_WORK_ROOT:-/tmp/hdlcpp-sv-$UID}")
mkdir -p -- "$work"
report_dir=$(mktemp -d "$work/comparison.XXXXXXXX")
report=$report_dir/comparison.tsv
printf 'Fixture\tThreads\tCycles\tVerilator s\tNative graph s\tSpeedup\tCheck\n' > "$report"
failed=0
for fixture in opentitan veer-eh2 vortex serv; do
    log=$report_dir/$fixture.log
    label=$fixture
    args=()
    if [[ "$fixture" == opentitan ]]; then
        label=$opentitan_label
        args=("${opentitan_args[@]}")
    fi
    if "$test_dir/$fixture/.compare.sh" "${args[@]}" 2>&1 | tee "$log"; then
        result=$(sed -n 's/^BENCH_REPORT //p' "$log")
        if [[ -f "$result" ]]; then
            cat -- "$result" >> "$report"
            continue
        fi
    fi
    failed=1
    if [[ -n ${BENCH_THREADS:-} ]]; then
        threads=("$BENCH_THREADS")
    elif [[ "$label" == opentitan-earlgrey ]]; then
        threads=(1)
    else
        threads=(1 4 8)
    fi
    for count in "${threads[@]}"; do
        printf '%s\t%s\t-\t-\t-\t-\tFAILED\n' "$label" "$count" >> "$report"
    done
done
printf '\nCombined comparison (%s)\n' "$report"
if command -v column >/dev/null; then
    column -ts $'\t' "$report"
else
    cat -- "$report"
fi
exit "$failed"
