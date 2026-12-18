#!/usr/bin/env bash
set -euo pipefail

test_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [[ ${1:-} == --help ]]; then
    printf '%s\n' 'Compare CVA6, OpenC910, OpenTitan Ibex, VeeR EH2, Vortex and SERV at one, four and eight threads.'
    printf '%s\n' 'The report lists simulator compilation and workload run times separately and shared HDLCPP conversion once per design.'
    printf '%s\n' 'Every comparison recompiles the simulators. C++ build jobs match each simulator’s reported thread count.'
    printf '%s\n' 'Use --earlgrey to run the full Earl Grey AES test for the OpenTitan comparison.'
    printf '%s\n' 'Use --8threads to run all six matrix-multiply comparisons at eight threads.'
    printf '%s\n' 'Use BENCH_THREADS for the four script-only benchmarks, BENCH_WORK_ROOT for the combined report, and the individual build overrides.'
    exit 0
fi
eight=0
opentitan_args=()
opentitan_label=opentitan-ibex
if [[ ${1:-} == --8threads ]]; then
    eight=1
    shift
elif [[ ${1:-} == --earlgrey ]]; then
    opentitan_args=(--earlgrey)
    opentitan_label=opentitan-earlgrey
    shift
fi
if (( $# != 0 )); then
    printf '%s\n' 'Usage compare-benchmarks.sh [--earlgrey|--8threads|--help]' >&2
    exit 2
fi

collect_rows() {
    local result=$1
    LC_ALL=C awk -F '\t' -v fixture="$fixture" -v label="$label" -v counts="${threads[*]}" '
        BEGIN {
            OFS=FS
            detailed=(fixture=="cva6" || fixture=="openc910")
            run_field=(fixture=="cva6" ? 4 : 3)
            count=split(counts, requested, " ")
        }
        !detailed && NF==11 && $1==label { pairs[$2]=$0; next }
        detailed && $1=="hdlcpp" { conversion=$2; next }
        detailed && $1 ~ /^(verilator|cpphdl-native-graph)(-(4|8)threads)?$/ {
            threads=($1 ~ /-8threads$/ ? 8 : ($1 ~ /-4threads$/ ? 4 : 1))
            backend=($1 ~ /^verilator/ ? "verilator" : "native")
            build[threads, backend]=$2
            run[threads, backend]=$run_field
            cycles[threads, backend]=$(run_field+1)
            check[threads, backend]=$(run_field+3)
        }
        function value(field) { return field=="" || field=="unmeasured" ? "-" : field }
        END {
            for (i=1; i<=count; i++) {
                threads=requested[i]
                if (!detailed && threads in pairs) {
                    print pairs[threads]
                    continue
                }
                shared=(i==1 ? value(conversion) : "-")
                verilator_check=check[threads, "verilator"]
                native_check=check[threads, "native"]
                verilator_run=value(run[threads, "verilator"])
                native_run=value(run[threads, "native"])
                if (verilator_check=="PASS" && native_check=="PASS" &&
                    cycles[threads, "verilator"]==cycles[threads, "native"] &&
                    verilator_run+0>0 && native_run+0>0) {
                    status="PASS"
                    speedup=sprintf("%.3fx", verilator_run/native_run)
                } else {
                    status="FAILED"
                    speedup="-"
                    failed=1
                }
                native_threads=(native_check=="PASS" ? threads : "-")
                print label, threads, native_threads, value(cycles[threads, "verilator"]), shared,
                    value(build[threads, "verilator"]), verilator_run,
                    value(build[threads, "native"]), native_run, speedup, status
            }
            exit failed
        }
    ' "$result"
}

work=$(realpath -m "${BENCH_WORK_ROOT:-/tmp/hdlcpp-sv-$UID}")
mkdir -p -- "$work"
report_dir=$(mktemp -d "$work/comparison.XXXXXXXX")
report=$report_dir/comparison.tsv
printf 'Fixture\tVerilator threads\tNative graph threads\tCycles\tHDLCPP conversion s\tVerilator compile s\tVerilator run s\tNative graph compile s\tNative graph run s\tSpeedup\tCheck\n' > "$report"
failed=0
for fixture in cva6 openc910 opentitan veer-eh2 vortex serv; do
    log=$report_dir/$fixture.log
    label=$fixture
    args=()
    if [[ "$fixture" == opentitan ]]; then
        label=$opentitan_label
        args=("${opentitan_args[@]}")
    fi
    if ((eight)); then
        args+=(--8threads)
        threads=(8)
    elif [[ "$fixture" != cva6 && "$fixture" != openc910 && -n ${BENCH_THREADS:-} ]]; then
        threads=("$BENCH_THREADS")
    elif [[ "$label" == opentitan-earlgrey ]]; then
        threads=(1)
    else
        threads=(1 4 8)
    fi
    "$test_dir/$fixture/.compare.sh" "${args[@]}" 2>&1 | tee "$log" || failed=1
    result=$(sed -n 's/^BENCH_REPORT //p' "$log")
    if [[ ! -f "$result" ]]; then result=/dev/null; fi
    collect_rows "$result" >> "$report" || failed=1
done
printf '\nCombined comparison (%s)\n' "$report"
if command -v column >/dev/null; then
    column -ts $'\t' "$report"
else
    cat -- "$report"
fi
exit "$failed"
