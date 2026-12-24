#!/usr/bin/env bash
set -euo pipefail

test_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$test_dir/benchmark-threads.sh"
if [[ " $* " == *' --help '* ]]; then
    printf '%s\n' 'Compare CVA6, OpenC910, OpenTitan Ibex, VeeR EH2, Vortex, SERV and VexRiscv at 1, 4 and 8 threads. VexRiscv also runs at 2.'
    printf '%s\n' 'The report lists simulator compilation and workload run times separately and shared HDLCPP conversion once per design.'
    printf '%s\n' 'Every comparison recompiles the simulators. C++ build jobs match each simulator’s reported thread count.'
    printf '%s\n' 'Use --earlgrey to run the full Earl Grey AES test for the OpenTitan comparison.'
    printf '%s\n' 'Use --8threads to run all matrix-multiply comparisons at eight threads.'
    printf '%s\n' 'Use --16_threads to add the 16-thread pair to the BENCH_THREADS selection.'
    printf '%s\n' 'Set BENCH_THREADS to 1, 4 or 8 to select a single thread count for all fixtures. BENCH_WORK_ROOT selects the report directory.'
    exit 0
fi
eight=0
include_sixteen=0
opentitan_args=()
opentitan_label=opentitan-ibex
for argument; do
    case "$argument" in
        --8threads) eight=1 ;;
        --16_threads) include_sixteen=1 ;;
        --earlgrey)
            opentitan_args=(--earlgrey)
            opentitan_label=opentitan-earlgrey ;;
        *) printf '%s\n' 'Usage: compare-benchmarks.sh [--earlgrey] [--8threads] [--16_threads] [--help]' >&2
           exit 2 ;;
    esac
done
if ((eight)); then BENCH_THREADS=8; fi

collect_rows() {
    local result=$1
    LC_ALL=C awk -F '\t' -v fixture="$fixture" -v label="$label" -v counts="${benchmark_threads[*]}" '
        BEGIN {
            OFS=FS
            detailed=(fixture=="cva6" || fixture=="openc910")
            run_field=(fixture=="cva6" ? 4 : 3)
            count=split(counts, requested, " ")
        }
        !detailed && NF==11 && $1==label {
            if ($2 != $3) {
                print label ": thread count mismatch: Verilator " $2 ", native graph " $3 > "/dev/stderr"
                $10="-"
                $11="FAILED"
                failed=1
            }
            pairs[$2]=$1 OFS $2 OFS $4 OFS $5 OFS $6 OFS $7 OFS $8 OFS $9 OFS $10 OFS $11
            next
        }
        detailed && $1=="hdlcpp" { conversion=$2; next }
        detailed && $1 ~ /^(verilator|cpphdl-native-graph)(-[0-9]+threads)?$/ {
            threads=1
            if (match($1, /[0-9]+threads$/)) threads=substr($1,RSTART)+0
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
                print label, threads, value(cycles[threads, "verilator"]), shared,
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
printf 'Fixture\tThreads\tCycles\tHDLCPP conversion s\tVerilator compile s\tVerilator run s\tNative graph compile s\tNative graph run s\tSpeedup\tCheck\n' > "$report"
failed=0
for fixture in cva6 openc910 opentitan veer-eh2 vortex serv vexriscv; do
    benchmark_defaults "$fixture"
    benchmark_select_threads "${BENCH_THREADS:-}" "$include_sixteen"
    log=$report_dir/$fixture.log
    label=$fixture
    args=()
    if [[ "$fixture" == opentitan ]]; then
        label=$opentitan_label
        args=("${opentitan_args[@]}")
    fi
    if ((eight)); then args+=(--8threads); fi
    if ((include_sixteen)); then args+=(--16_threads); fi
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
