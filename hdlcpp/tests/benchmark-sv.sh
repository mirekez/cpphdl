#!/usr/bin/env bash
# Shared by the script-only SystemVerilog benchmarks.
source "$(dirname -- "${BASH_SOURCE[0]}")/benchmark-threads.sh"
fixture_inputs=()

die() { printf '%s: %s\n' "$project" "$*" >&2; exit 1; }

find_tool() {
    local candidate
    for candidate in "$@"; do
        if candidate=$(command -v -- "$candidate") && [[ -x "$candidate" ]]; then
            realpath -ms -- "$candidate"
            return
        fi
    done
    die "could not find $*"
}

stage() {
    local name=$1
    shift
    printf '+ %s (%s/%s.log)\n' "$name" "$run" "$name"
    if ! "$@" > "$run/$name.log" 2>&1; then
        tail -40 "$run/$name.log" >&2
        die "$name failed"
    fi
}

checkout() (
    # Separate build directories share one pinned checkout per test.
    exec 8<"$script_dir"
    flock 8
    if [[ ! -e "$source" && ! -L "$source" ]]; then
        local clone
        clone=$(mktemp -d "$script_dir/.$project-clone.XXXXXXXX")
        trap 'rm -rf -- "$clone"' EXIT
        git -C "$clone" init -q
        git -C "$clone" remote add origin "$url"
        git -C "$clone" fetch -q --depth=1 origin "$revision"
        git -C "$clone" checkout -q --detach FETCH_HEAD
        mv -T -- "$clone" "$source"
    fi
    [[ -e "$source/.git" && $(git -C "$source" rev-parse HEAD) == "$revision" ]] ||
        die "expected $revision in $source"
)

compile_verilator() {
    # Serial elaboration avoids the V3TSP variable-ordering race in Verilator
    # versions affected by issue #7194.
    "$verilator" --cc --exe --build --verilate-jobs 1 --build-jobs "$threads" --threads "$threads" \
        --top-module benchmark --Mdir "$run/verilator" -Wno-fatal \
        -CFLAGS "-O2 -std=c++17 -DBENCH_SIM_THREADS=$threads $verilator_flags" -LDFLAGS '-static-libstdc++ -static-libgcc' \
        -f "$run/sources.f" "$run/runner.cpp"
}

native_worker_count() {
    local workers
    workers=$(sed -n 's/.*__cpphdl_thread_count = \([0-9]*\);.*/\1/p' "$run/model.h")
    workers=${workers:-1}
    if [[ -f "$run/blocks.h" ]]; then
        [[ "$workers" == 1 ]] || die "temporal workers require a scalar graph"
        workers=$(awk '/^#define BENCH_BLOCK_THREADS / {print $3}' "$run/blocks.h")
    fi
    [[ "$workers" == "$threads" ]] ||
        die "native graph generated $workers workers for $threads requested threads"
    printf '%s\n' "$workers"
}

compile_native() {
    local source_file workers
    stage build-graph-emitter "$cxx" -std=c++23 -O1 "-I$repo/include" \
        "$repo/tools/cpphdl-graph-emit.cpp" -static-libstdc++ -static-libgcc -o lower
    find "$run" -maxdepth 1 -type f -name 'model.part.*' -delete
    local lanes=$threads
    local -a options=()
    rm -f blocks.h
    if [[ ${block_simulation:-0} == 1 && ${BENCH_TEMPORAL:-1} == 1 && $threads -gt 1 ]]; then
        (( threads <= 256 )) || die 'at most 256 temporal workers supported'
        lanes=1
        options+=(--checkpoints)
        printf '#define BENCH_BLOCK_THREADS %s\n' "$threads" > blocks.h
    fi
    stage emit-graph ./lower "$fixture/model.graph" model.h 512 "$lanes" memories.tsv 64 "${options[@]}"
    workers=$(native_worker_count)
    printf 'Native graph workers and C++ compile jobs: %s (requested %s)\n' "$workers" "$threads"
    local -a flags=(-std=c++23 -O2 -g0 -pthread -DFIX_SYNCHRO_STALLING_LOCK "-I$repo/include" -DNATIVE)
    if [[ -f blocks.h ]]; then flags+=(-include "$run/blocks.h"); fi
    local -a sources=("$run/runner.cpp") objects=()
    for source_file in "$run/"model.part.*.cpp; do
        if [[ -f "$source_file" ]]; then sources+=("$source_file"); fi
    done
    printf '%s\0' "${sources[@]}" | xargs -0 -P "$workers" -I '{}' bash -euc '
        source_file=$1
        shift
        exec "$@" -c "$source_file" -o "$source_file.o"
    ' bash '{}' "$cxx" "${flags[@]}" > "$run/compile-native.log" 2>&1 ||
        { tail -40 "$run/compile-native.log" >&2; die 'native C++ compilation failed'; }
    for source_file in "${sources[@]}"; do objects+=("$source_file.o"); done
    stage link-native "$cxx" "${objects[@]}" -pthread -static-libstdc++ -static-libgcc \
        -Wl,-l:libatomic.a -o "$run/native"
}

write_simulator_adapter() {
    cat > simulator.h <<'EOF'
#pragma once
#ifdef NATIVE
#include "model.h"
using Dut = cpphdl_native::Model;
#define PORT(name) dut.name[0]
inline void settle(Dut& dut) { dut.eval(false); }
inline void tick(Dut& dut) {
    dut.clk[0] = 1;
    dut.step();
    dut.clk[0] = 0;
    dut.step();
}
#else
#include "Vbenchmark.h"
using Dut = Vbenchmark;
#define PORT(name) dut.name
inline void settle(Dut& dut) { dut.clk = 0; dut.eval(); }
inline void tick(Dut& dut) { dut.clk = 1; dut.eval(); settle(dut); }
#endif
EOF
}

rv32_program() {
    local origin=$1 mailbox=$2 isa=${3:-rv32imac_zicsr_zifencei}
    local -a runtime=("${@:4}")
    local gcc cross
    gcc=$(find_tool "${CROSS_COMPILE:+${CROSS_COMPILE}gcc}" \
        "${RISCV_HOME:+$RISCV_HOME/bin/riscv32-unknown-elf-gcc}" \
        "${RISCV_HOME:+$RISCV_HOME/bin/riscv64-unknown-elf-gcc}" riscv64-unknown-elf-gcc \
        riscv32-unknown-elf-gcc "$HOME/riscv/bin/riscv64-unknown-elf-gcc")
    cross=${gcc%gcc}
    cat > start.S <<'EOF'
.section .text.start, "ax"
.global _start
_start:
    la sp, __stack
    call main
    li t0, MAILBOX
    addi a0, a0, 256
    sw a0, 0(t0)
1:  j 1b
.global printstr
printstr:
    li t0, MAILBOX
1:  lbu t1, 0(a0)
    beqz t1, 2f
    sb t1, 0(t0)
    addi a0, a0, 1
    j 1b
2:  ret
EOF
    cat > workload.ld <<EOF
ENTRY(_start)
SECTIONS {
  . = $origin;
  .text : { *(.text.start) *(.text*) }
  .rodata : { *(.rodata*) *(.srodata*) }
  .data : { *(.data*) *(.sdata*) }
  .bss (NOLOAD) : { *(.bss*) *(.sbss*) *(COMMON) }
  __stack = 0x20000;
}
EOF
    local -a flags=("-march=$isa" -mabi=ilp32 -mno-relax -msmall-data-limit=0)
    "${cross}g++" "${flags[@]}" "${rv32_workload_flags[@]}" -O2 -ffreestanding -fno-pie -fno-exceptions -fno-rtti \
        -fno-stack-protector -c "$test_dir/cva6/matrix_multiply_large.cpp" -o workload.o || return
    "${cross}gcc" "${flags[@]}" -DMAILBOX="$mailbox" -c start.S -o start.o || return
    "${cross}gcc" "${flags[@]}" -O2 -ffreestanding -fno-pie -nostdlib -static -no-pie \
        -Wl,--no-relax,--build-id=none -T workload.ld start.o workload.o "${runtime[@]}" -o workload.elf || return
    "${cross}objcopy" -O binary workload.elf workload.bin
}

run_benchmark_binary() {
    local backend=$1 binary=$2 log="$run/run-$1.log"
    stage "run-$backend" "${affinity[@]}" "$binary" "${run_args[@]}"
    grep -qx 'BENCH_PASS' "$log" || die "$backend did not pass"
    grep -E '^BENCH_RESULT .+' "$log" > "$run/$backend.result" || die "$backend produced no result"
    grep -E '^BENCH_SECONDS [0-9]+[.][0-9]+$' "$log" > "$run/$backend.seconds" ||
        die "$backend produced no timing"
    [[ $(wc -l < "$run/$backend.result") -eq 1 && $(wc -l < "$run/$backend.seconds") -eq 1 ]] ||
        die "$backend produced more than one result or timing"
    grep '^Temporal:' "$log" || true
    cat "$run/$backend.result" "$run/$backend.seconds"
    printf 'BENCH_PASS\n'
}

record_build_time() {
    LC_ALL=C awk -v start="$1" -v end="$EPOCHREALTIME" 'BEGIN {printf "%.6f\n", end-start}' > "$2"
}

read_build_time() {
    if [[ -s "$1" ]]; then cat -- "$1"; else printf '%s\n' -; fi
}

write_comparison() {
    cmp "$run/verilator.result" "$run/native.result" || die 'backend results differ'
    local cycles
    cycles=$(sed -nE 's/^BENCH_RESULT cycles=([0-9]+) .*/\1/p' "$run/native.result")
    [[ "$cycles" =~ ^[1-9][0-9]*$ ]] || die 'missing cycle count'
    local verilator_build native_build workers
    verilator_build=$(read_build_time "$run/verilator.build-seconds")
    native_build=$(read_build_time "$run/native.build-seconds")
    workers=$(native_worker_count)
    LC_ALL=C awk -v fixture="${report_fixture:-$project}" -v threads="$threads" -v workers="$workers" -v cycles="$cycles" \
        -v conversion="${1:--}" -v verilator_build="$verilator_build" -v native_build="$native_build" '
        FNR==NR { baseline=$2; next }
        baseline>0 && $2>0 {
            printf "%s\t%s\t%s\t%s\t%s\t%s\t%.9f\t%s\t%.9f\t%.3fx\tPASS\n",
                fixture, threads, workers, cycles, conversion, verilator_build, baseline, native_build, $2, baseline/$2
            ok=1
        }
        END { exit !ok }
    ' "$run/verilator.seconds" "$run/native.seconds" > "$run/comparison.tsv"
    LC_ALL=C awk -F '\t' '{
        printf "Verilator (%s threads) build %s s, run %.6f s. Native graph (%s threads) build %s s, run %.6f s. Speedup %s\n",
            $2, $6, $7, $3, $8, $9, $10
    }' "$run/comparison.tsv"
}

record_comparison() {
    local conversion_seconds=-
    if [[ -z "$reference" ]]; then
        reference="$run/verilator.result"
        conversion_seconds=$(read_build_time "$fixture/hdlcpp.build-seconds")
    else
        cmp "$reference" "$run/verilator.result" || die 'Verilator results differ across thread counts'
    fi
    write_comparison "$conversion_seconds"
    cat "$run/comparison.tsv" >> "$report"
}

print_comparison_table() {
    LC_ALL=C awk -F '\t' '
        NR == 1 {
            printf "\n%s comparison\n", $1
            if ($5 != "-") printf "HDLCPP conversion  %s s\n", $5
            row = "%7s  %10s  %17s  %15s  %14s  %13s  %9s  %s\n"
            printf row, "Threads", "Cycles", "Verilator build s", "Verilator run s",
                        "Native build s", "Native run s", "Speedup", "Check"
        }
        { printf row, $2, $4, $6, $7, $8, $9, $10, $11 }
    ' "$1"
    printf 'Report: %s\n' "$1"
}

prepare_benchmark() {
    checkout
    [[ ! -f "$fixture/prepared" ]] || return 0
    mkdir -p "$fixture"
    run=$fixture
    cd "$run"
    printf '%s benchmark fixture at %s\n' "$project" "$run"
    write_simulator_adapter
    prepare_fixture
    [[ -s sources.f && -s runner.cpp && -s workload.bin ]] || die 'fixture preparation is incomplete'
    touch prepared
}

build_conversion() {
    (( !conversion_ready )) || return 0
    local signature started stamp="$fixture/hdlcpp.built"
    signature=$(stat -Lc '%n %s %y' "$hdlcpp")
    run=$fixture
    cd "$run"
    if (( rebuild )) || [[ ! -s "$fixture/model.graph" || ! -f "$stamp" || $(<"$stamp") != "$signature" ]]; then
        if [[ -e model.next.graph ]]; then unlink model.next.graph; fi
        started=$EPOCHREALTIME
        stage hdlcpp "$hdlcpp" --native-graph --single-unit --top benchmark \
            --output "$fixture/model.next.graph" -f "$fixture/sources.f"
        [[ -s "$fixture/model.next.graph" ]] || die 'HDLCPP did not emit a graph'
        if [[ -e "$stamp" ]]; then unlink "$stamp"; fi
        mv -- "$fixture/model.next.graph" "$fixture/model.graph"
        record_build_time "$started" "$fixture/hdlcpp.build-seconds"
        printf '%s\n' "$signature" > "$stamp"
    fi
    conversion_ready=1
}

build_benchmark_backend() {
    local backend=$1 binary tool signature cxx verilator started verilator_flags=
    case "$backend" in
        verilator)
            verilator=$(find_tool "${VERILATOR:-}" "$repo/.conda/bin/verilator" verilator)
            tool=$verilator
            # Busy-waiting for a descheduled peer can stall every simulated edge.
            if [[ ${avoid_oversubscribed_spins:-0} == 1 ]] && ((threads > $("${affinity[@]}" nproc))); then
                verilator_flags=-DVL_LOCK_SPINS=0
                printf 'Verilator: disabling spin waits for %s threads on a smaller CPU set.\n' "$threads"
            fi
            binary=verilator/Vbenchmark ;;
        native)
            build_conversion
            cxx=$(find_tool "${CPPHDL_CXX:-}" "$repo/.conda/bin/clang++" clang++)
            tool=$cxx
            binary=native ;;
    esac
    run="$fixture/threads-$threads"
    mkdir -p "$run"
    cd "$run"
    signature=$(stat -Lc '%n %s %y' "$tool")
    signature+="$verilator_flags"
    if [[ "$backend" == native ]]; then
        signature+=$(stat -Lc '%n %s %y' "$fixture/model.graph")
        signature+=$(sha256sum "$repo/tools/cpphdl-graph-emit.cpp" "$repo/include/"cpphdl_graph*.h)
    fi
    if (( !rebuild )) && [[ -x "$binary" && -f "$backend.built" && $(<"$backend.built") == "$signature" ]]; then
        printf '%s (%s threads): cached build\n' "$backend" "$threads"
        return
    fi
    if [[ -e "$backend.built" ]]; then unlink "$backend.built"; fi
    cp -- "$fixture/runner.cpp" "$fixture/simulator.h" "$fixture/sources.f" .
    if [[ ${block_simulation:-0} == 1 ]]; then cp -- "$test_dir/benchmark-blocks.h" .; fi
    if [[ -f "$fixture/workload.h" ]]; then cp -- "$fixture/workload.h" .; fi
    started=$EPOCHREALTIME
    if [[ "$backend" == verilator ]]; then
        if [[ -d verilator ]]; then find verilator -mindepth 1 -delete; fi
        stage build-verilator compile_verilator
    else
        compile_native
    fi
    [[ -x "$binary" ]] || die "$backend did not produce a simulator"
    record_build_time "$started" "$backend.build-seconds"
    printf '%s\n' "$signature" > "$backend.built"
}

run_benchmark_backend() {
    local backend=$1 binary=$1
    if [[ "$backend" == verilator ]]; then binary=verilator/Vbenchmark; fi
    run="$fixture/threads-$threads"
    [[ -f "$run/$backend.built" && -x "$run/$binary" ]] ||
        die "$backend ($threads threads) has no successful build; build that backend first"
    cd "$run"
    run_benchmark_binary "$backend" "$run/$binary"
}

benchmark_help() {
    printf '%s\n' "$description" \
        "Use .build_$project.sh to prepare the workload and .build_all.sh to compile the simulators." \
        "Both .build_all.sh and .compare.sh use ${benchmark_counts[*]} threads in order by default." \
        'Build and run wrappers select one backend and thread count.' \
        'build.sh prepare | build <backend> | run <backend> | build-all | compare' \
        'Backends: hdlcpp, verilator and cpphdl-native-graph (add -Nthreads to select multiple threads).' \
        '--8threads selects eight threads for build-all or compare. Comparisons always rebuild.' \
        '--16_threads adds 16 threads to build-all or compare.' \
        'Use --rebuild to force recompilation in the separate build scripts.' \
        'Tools: VERILATOR, HDLCPP, CPPHDL_CXX, CROSS_COMPILE. Missing HDLCPP is built automatically.' \
        'Overrides: BENCH_WORK_ROOT, BENCH_THREADS, BENCH_CPUS. BENCH_TEMPORAL=0 selects within-cycle scheduling.' \
        "Set BENCH_THREADS to one of ${benchmark_counts[*]} to select a single pair. C++ build jobs match the simulator worker count."
    printf 'Source checkout %s/%s\n' "$script_dir" "$project"
    printf 'Default build and log directory /tmp/hdlcpp-sv-%s/%s\n' "$UID" "$project"
}

benchmark_main() {
    local action=${1:-help} backend= argument threads
    local rebuild=0 conversion_ready=0 include_sixteen=0
    local -a thread_counts=()
    if [[ "$action" == help || "$action" == --help || " $* " == *' --help '* ]]; then benchmark_help; return; fi
    shift
    case "$action" in
        build|run)
            backend=${1:-}
            case "$backend" in
                hdlcpp|verilator|cpphdl-native-graph) thread_counts=(1) ;;
                verilator-2threads|cpphdl-native-graph-2threads) thread_counts=(2) ;;
                verilator-4threads|cpphdl-native-graph-4threads) thread_counts=(4) ;;
                verilator-8threads|cpphdl-native-graph-8threads) thread_counts=(8) ;;
                verilator-16threads|cpphdl-native-graph-16threads) thread_counts=(16) ;;
                *) die 'expected one backend; see build.sh --help' ;;
            esac
            backend=${backend%-*threads}
            if [[ "$backend" == cpphdl-native-graph ]]; then backend=native; fi
            [[ "$action/$backend" != run/hdlcpp ]] || die 'hdlcpp conversion has no simulator to run'
            shift ;;
        verilator|native) thread_counts=("${BENCH_THREADS:-1}") ;;
        all|build-all|compare)
            if [[ "$action" == compare ]]; then
                rebuild=1
                export CCACHE_DISABLE=1 OBJCACHE=
            fi ;;
        prepare) ;;
        *) die "unknown action $action" ;;
    esac
    for argument; do
        case "$argument" in
            --16_threads)
                [[ "$action" == compare || "$action" == build-all ]] || die '--16_threads requires compare or build-all'
                include_sixteen=1 ;;
            --8threads)
                [[ "$action" == build-all || "$action" == compare ]] || die '--8threads requires build-all or compare'
                local BENCH_THREADS=8 ;;
            --rebuild)
                [[ "$action" != run ]] || die '--rebuild requires a build action'
                rebuild=1 ;;
            *) die "unexpected argument $argument" ;;
        esac
    done
    if [[ "$action" == all || "$action" == build-all || "$action" == compare ]]; then
        benchmark_select_threads "${BENCH_THREADS:-}" "$include_sixteen"
        thread_counts=("${benchmark_threads[@]}")
    fi
    for threads in "${thread_counts[@]}"; do
        [[ "$threads" =~ ^[1-9][0-9]*$ ]] || die 'thread count must be a positive integer'
    done
    local test_dir repo work source fixture run fixture_id report reference= hdlcpp
    test_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
    repo=$(cd "$test_dir/../.." && pwd)
    work=$(realpath -m "${BENCH_WORK_ROOT:-/tmp/hdlcpp-sv-$UID}/$project")
    [[ "$work" != *[[:space:]]* ]] || die 'benchmark work path must have no whitespace'
    case "$action/$backend" in
        build/hdlcpp|build/native|native/|build-all/|all/|compare/)
            hdlcpp=$(bash "$test_dir/benchmark-hdlcpp.sh") ;;
    esac
    mkdir -p "$work"
    source=$test_dir/$project/$project
    exec 9>"$work/.lock"
    flock 9
    fixture_id=$({
        printf '%s\n' "$revision" "${CROSS_COMPILE:-}" "${RISCV_HOME:-}"
        sha256sum "$test_dir/benchmark-sv.sh" "$test_dir/$project/build.sh" "$test_dir/cva6/matrix_multiply_large.cpp"
        if ((${#fixture_inputs[@]})); then sha256sum "${fixture_inputs[@]}"; fi
        printf 'short=%s\n' "${short_workload:-0}"
        if [[ ${block_simulation:-0} == 1 ]]; then
            sha256sum "$test_dir/benchmark-blocks.h"
            printf 'temporal=%s\n' "${BENCH_TEMPORAL:-1}"
        fi
    } | sha256sum)
    fixture="$work/fixture-${fixture_id%% *}"
    local -a run_args=("$fixture/workload.bin") affinity=()
    if [[ -n ${BENCH_CPUS:-} ]]; then affinity=(taskset -c "$BENCH_CPUS"); fi
    if [[ "$action" == run ]]; then
        [[ -f "$fixture/prepared" ]] || die "fixture is missing; run .build_$project.sh"
        threads=${thread_counts[0]}
        run_benchmark_backend "$backend"
        return
    fi
    if (( rebuild )) && [[ ( "$action" == prepare || "$action" == compare ) && -f "$fixture/prepared" ]]; then
        unlink "$fixture/prepared"
    fi
    prepare_benchmark
    if [[ "$action" == prepare ]]; then return; fi
    if [[ "$action" == compare ]]; then
        report=$(mktemp "$fixture/comparison.XXXXXXXX.tsv")
        printf 'BENCH_REPORT %s\n' "$report"
    fi
    for threads in "${thread_counts[@]}"; do
        case "$action" in
            build)
                if [[ "$backend" == hdlcpp ]]; then build_conversion; else build_benchmark_backend "$backend"; fi ;;
            verilator|native) build_benchmark_backend "$action" ;;
            build-all|all|compare)
                build_benchmark_backend verilator
                build_benchmark_backend native ;;
        esac
        if [[ "$action" == compare ]]; then
            run_benchmark_backend verilator
            run_benchmark_backend native
            record_comparison
        fi
    done
    if [[ "$action" == compare ]]; then print_comparison_table "$report"; fi
}
