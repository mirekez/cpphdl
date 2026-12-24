#!/usr/bin/env bash
# Check the combined report without downloading cores or compiling RTL.
set -euo pipefail
fixtures=$(cd "$(dirname "$0")/../../hdlcpp/tests" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp "$fixtures"/{benchmark-threads.sh,compare-benchmarks.sh} "$tmp/"
export BENCH_WORK_ROOT="$tmp"
unset BENCH_THREADS
cd "$tmp"
for fixture in cva6 openc910 opentitan veer-eh2 vortex serv vexriscv; do
    mkdir "$fixture"
    cat > "$fixture/.compare.sh" <<'EOF'
#!/usr/bin/env bash
set -eu
fixture=$(basename "$(dirname "$0")")
report="$BENCH_WORK_ROOT/$fixture.tsv"
echo "BENCH_REPORT $report"
counts=(1 4 8)
if [[ $fixture == vexriscv ]]; then counts=(1 2 4 8); fi
if [[ $fixture == opentitan ]]; then fixture=opentitan-ibex; fi
if [[ -n ${BENCH_THREADS:-} ]]; then counts=("$BENCH_THREADS"); fi
if [[ ${1:-} == --16_threads ]]; then counts+=(16); fi
for threads in "${counts[@]}"; do
    suffix="-$threads"threads
    if [[ $threads == 1 ]]; then suffix=; fi
    case $fixture in
        cva6|openc910)
            build=1
            if [[ $fixture == cva6 ]]; then build+=$'\tfresh'; fi
            for backend in verilator cpphdl-native-graph; do
                printf '%s%s\t%s\t1\t100\t10\tPASS\n' "$backend" "$suffix" "$build"
            done ;;
        *) printf '%s\t%s\t%s\t100\t1\t1\t1\t1\t1\t1.000x\tPASS\n' "$fixture" "$threads" "$threads" ;;
    esac
done > "$report"
EOF
    chmod +x "$fixture/.compare.sh"
done

check() {
    local rows=$1 counts=$2 report
    shift 2
    ./compare-benchmarks.sh "$@" > output
    report=$(sed -n 's/^Combined comparison (\(.*\))$/\1/p' output)
    [[ $(wc -l < "$report") == "$((rows+1))" ]]
    [[ $(awk '$1=="vexriscv" {print $2}' "$report" | paste -sd ' ') == "$counts" ]]
}
check 22 "1 2 4 8"
check 29 "1 2 4 8 16" --16_threads
BENCH_THREADS=4 check 14 "4 16" --16_threads
