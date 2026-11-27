#!/usr/bin/env bash
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/.run_XiangShan_cpphdl.sh" "optimize-combs" "$@"
