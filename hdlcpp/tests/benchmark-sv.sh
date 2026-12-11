#!/usr/bin/env bash
# Shared by the script-only SystemVerilog benchmarks.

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

checkout() {
    if [[ ! -d "$source/.git" ]]; then
        local clone
        clone=$(mktemp -d "$work/checkout.XXXXXXXX")
        git -C "$clone" init -q
        git -C "$clone" remote add origin "$url"
        git -C "$clone" fetch -q --depth=1 origin "$revision"
        git -C "$clone" checkout -q --detach FETCH_HEAD
        mv -T -- "$clone" "$source"
    fi
    [[ $(git -C "$source" rev-parse HEAD) == "$revision" ]] ||
        die "expected $revision in $source"
}

compile_verilator() {
    # Serial elaboration avoids the V3TSP variable-ordering race in Verilator
    # versions affected by issue #7194. C++ compilation still uses BENCH_JOBS.
    "$verilator" --cc --exe --build --verilate-jobs 1 --build-jobs "$jobs" --threads "$threads" \
        --top-module benchmark --Mdir "$run/verilator" -Wno-fatal \
        -CFLAGS '-O2 -std=c++17' -LDFLAGS '-static-libstdc++ -static-libgcc' \
        -f "$run/sources.f" "$run/runner.cpp"
}

compile_native() {
    local source_file workers
    stage hdlcpp "$hdlcpp" --native-graph --single-unit --top benchmark --output model.graph -f "$run/sources.f"
    stage build-graph-emitter "$cxx" -std=c++23 -O1 "-I$repo/include" \
        "$repo/tools/cpphdl-graph-emit.cpp" -static-libstdc++ -static-libgcc -o lower
    stage emit-graph ./lower model.graph model.h 512 "$threads" memories.tsv 64
    workers=$(sed -n 's/.*__cpphdl_thread_count = \([0-9]*\);.*/\1/p' model.h)
    printf 'Native graph workers: %s (requested %s)\n' "${workers:-1}" "$threads"
    local -a flags=(-std=c++23 -O2 -g0 -pthread -DFIX_SYNCHRO_STALLING_LOCK "-I$repo/include" -DNATIVE)
    local -a sources=("$run/runner.cpp") objects=()
    for source_file in "$run/"model.part.*.cpp; do
        if [[ -f "$source_file" ]]; then sources+=("$source_file"); fi
    done
    printf '%s\0' "${sources[@]}" | xargs -0 -P "$jobs" -I '{}' bash -euc '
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
    gcc=$(find_tool "${CROSS_COMPILE:+${CROSS_COMPILE}gcc}" riscv64-unknown-elf-gcc \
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
    "${cross}g++" "${flags[@]}" -O2 -ffreestanding -fno-pie -fno-exceptions -fno-rtti \
        -fno-stack-protector -c "$test_dir/cva6/matrix_multiply_large.cpp" -o workload.o
    "${cross}gcc" "${flags[@]}" -DMAILBOX="$mailbox" -c start.S -o start.o
    "${cross}gcc" "${flags[@]}" -O2 -ffreestanding -fno-pie -nostdlib -static -no-pie \
        -Wl,--no-relax,--build-id=none -T workload.ld start.o workload.o "${runtime[@]}" -o workload.elf
    "${cross}objcopy" -O binary workload.elf workload.bin
}

compare_binaries() {
    stage run-verilator "${affinity[@]}" "$run/verilator/Vbenchmark" "${run_args[@]}"
    stage run-native "${affinity[@]}" "$run/native" "${run_args[@]}"
    local backend
    for backend in verilator native; do
        grep -x 'BENCH_PASS' "$run/run-$backend.log" >/dev/null || die "$backend did not pass"
        grep -E '^BENCH_RESULT .+' "$run/run-$backend.log" > "$run/$backend.result" ||
            die "$backend produced no result"
        grep -E '^BENCH_SECONDS [0-9]+[.][0-9]+$' "$run/run-$backend.log" > "$run/$backend.seconds" ||
            die "$backend produced no timing"
        [[ $(wc -l < "$run/$backend.result") -eq 1 && $(wc -l < "$run/$backend.seconds") -eq 1 ]] ||
            die "$backend produced more than one result or timing"
    done
    cmp "$run/verilator.result" "$run/native.result" || die 'backend results differ'
    cat "$run/native.result"
    local cycles
    cycles=$(sed -nE 's/^BENCH_RESULT cycles=([0-9]+) .*/\1/p' "$run/native.result")
    [[ "$cycles" =~ ^[1-9][0-9]*$ ]] || die 'missing cycle count'
    awk -v fixture="${report_fixture:-$project}" -v threads="$threads" -v cycles="$cycles" '
        FNR==NR { baseline=$2; next }
        baseline>0 && $2>0 {
            printf "%s\t%s\t%s\t%.9f\t%.9f\t%.3fx\tPASS\n", fixture, threads, cycles, baseline, $2, baseline/$2
            ok=1
        }
        END { exit !ok }
    ' "$run/verilator.seconds" "$run/native.seconds" > "$run/comparison.tsv"
    awk -F '\t' '{printf "Verilator %.6f s, native graph %.6f s, speedup %s\n", $4, $5, $6}' "$run/comparison.tsv"
    printf 'BENCH_REPORT %s\n' "$run/comparison.tsv"
}

benchmark_main() {
    local action=${1:-help} threads=${BENCH_THREADS:-1} jobs=${BENCH_JOBS:-4}
    if [[ "$action" == help || "$action" == --help || ${2:-} == --help ]]; then
        printf 'Usage %s {verilator|native|all|compare}\n' "$project"
        printf '%s\n' "$description"
        printf '%s\n' 'Tools: VERILATOR, HDLCPP, CPPHDL_CXX, CROSS_COMPILE.'
        printf '%s\n' 'Overrides: BENCH_WORK_ROOT, BENCH_THREADS, BENCH_JOBS, BENCH_CPUS.'
        printf '%s\n' 'BENCH_THREADS sets the native graph worker limit. The graph may use fewer workers.'
        printf 'Default work directory /tmp/hdlcpp-sv-%s/%s\n' "$UID" "$project"
        return
    fi
    (( $# == 1 )) || die 'expected one action'
    case "$action" in verilator|native|all|compare) ;; *) die "unknown action $action";; esac
    [[ "$threads" =~ ^[1-9][0-9]*$ && "$jobs" =~ ^[1-9][0-9]*$ ]] || die 'thread and job counts must be positive integers'
    local test_dir repo work source run
    test_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
    repo=$(cd "$test_dir/../.." && pwd)
    work=$(realpath -m "${BENCH_WORK_ROOT:-/tmp/hdlcpp-sv-$UID}/$project")
    [[ "$work" != *[[:space:]]* ]] || die 'benchmark work path must have no whitespace'
    mkdir -p "$work"
    source=$work/source
    exec 9>"$work/.lock"
    flock 9
    local verilator hdlcpp cxx
    if [[ "$action" != native ]]; then
        verilator=$(find_tool "${VERILATOR:-}" "$repo/.conda/bin/verilator" verilator)
    fi
    if [[ "$action" != verilator ]]; then
        hdlcpp=$(find_tool "${HDLCPP:-}" "$repo/build/hdlcpp/hdlcpp" "$repo/build/hdlcpp/Release/hdlcpp" hdlcpp)
        cxx=$(find_tool "${CPPHDL_CXX:-}" "$repo/.conda/bin/clang++" clang++)
    fi
    checkout
    run=$(mktemp -d "$work/run.XXXXXXXX")
    cd "$run"
    printf '%s benchmark at %s\n' "$project" "$run"
    local -a run_args=() affinity=()
    if [[ -n ${BENCH_CPUS:-} ]]; then affinity=(taskset -c "$BENCH_CPUS"); fi
    write_simulator_adapter
    prepare_fixture
    if [[ "$action" != native ]]; then stage build-verilator compile_verilator; fi
    if [[ "$action" != verilator ]]; then compile_native; fi
    if [[ "$action" == compare ]]; then compare_binaries; fi
}
