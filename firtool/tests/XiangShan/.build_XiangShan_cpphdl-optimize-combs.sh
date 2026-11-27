#!/usr/bin/env bash
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/.build_XiangShan.sh" "optimize-combs" "$@"
