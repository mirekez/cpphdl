#!/usr/bin/env bash
set -euo pipefail
script_dir=$(dirname -- "${BASH_SOURCE[0]}")
if [[ ${1:-} == --earlgrey ]]; then
    shift
    exec bash "$script_dir/earlgrey.sh" compare "$@"
fi
exec bash "$script_dir/build.sh" compare "$@"
