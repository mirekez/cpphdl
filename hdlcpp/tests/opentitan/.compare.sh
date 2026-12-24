#!/usr/bin/env bash
set -euo pipefail
script_dir=$(dirname -- "${BASH_SOURCE[0]}")
driver=build.sh
args=()
for argument; do
    if [[ "$argument" == --earlgrey ]]; then driver=earlgrey.sh; else args+=("$argument"); fi
done
exec bash "$script_dir/$driver" compare "${args[@]}"
