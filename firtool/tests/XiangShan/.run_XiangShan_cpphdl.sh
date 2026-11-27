#!/usr/bin/env bash
set -euo pipefail

backend=${1:-plain}
case "$backend" in
  plain|optimize-combs|native-graph) ;;
  *) printf 'usage: %s [plain|optimize-combs|native-graph] [IMAGE]\n' "$0" >&2; exit 2 ;;
esac
exec "$(dirname "${BASH_SOURCE[0]}")/.run_XiangShan.sh" "$backend" "${@:2}"
