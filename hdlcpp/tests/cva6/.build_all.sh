#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$SCRIPT_DIR/build.sh"

all=0
export CVA6_REBUILD=0
for argument; do
    case "$argument" in
        --help)
            echo 'Usage: .build_all.sh [--all] [--rebuild]'
            echo 'Build the CVA6 workload, HDLCPP conversion, and one- and four-thread simulators.'
            echo '--all also builds optimize-combs and default C++HDL.'
            echo '--rebuild rebuilds the conversion and simulators and discards partial backend objects.'
            exit 0 ;;
        --all) all=1 ;;
        --rebuild) CVA6_REBUILD=1 ;;
        *) echo 'Usage: .build_all.sh [--all] [--rebuild]' >&2; exit 2 ;;
    esac
done

initialize
exec 9> "$ROOT/.lock"
flock -n 9 || die "another CVA6 build/run owns $ROOT"
prepare
build_model hdlcpp
mapfile -t modes < <(simulator_backends "$all")
for mode in "${modes[@]}"; do
    if [[ "$mode" != verilator ]]; then build_model "$mode"; fi
done
