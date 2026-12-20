#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$SCRIPT_DIR/build.sh"

all=0 eight=0
export CVA6_REBUILD=0
for argument; do
    case "$argument" in
        --help)
            echo 'Usage: .build_all.sh [--all | --8threads] [--rebuild]'
            echo 'Build the CVA6 workload, HDLCPP conversion and both simulators at 1, 4 and 8 threads.'
            echo 'Defaults in this folder: ./cva6 for the checkout and ./build for artifacts.'
            echo 'Set RISCV_HOME to the RV32 toolchain directory. RISCV takes precedence if set.'
            echo '--all also builds optimize-combs and default C++HDL.'
            echo '--8threads builds only the eight-thread simulators.'
            echo '--rebuild rebuilds the conversion and simulators and discards partial backend objects.'
            exit 0 ;;
        --all) all=1 ;;
        --8threads) eight=1 ;;
        --rebuild) CVA6_REBUILD=1 ;;
        *) echo 'Usage: .build_all.sh [--all | --8threads] [--rebuild]' >&2; exit 2 ;;
    esac
done

((!all || !eight)) || die '--all and --8threads cannot be combined'
simulator_backends "$all" "$eight"
initialize
exec 9> "$ROOT/.lock"
flock -n 9 || die "another CVA6 build/run owns $ROOT"
prepare "${benchmark_modes[0]}"
build_model hdlcpp
for mode in "${benchmark_modes[@]:1}"; do
    build_model "$mode"
done
