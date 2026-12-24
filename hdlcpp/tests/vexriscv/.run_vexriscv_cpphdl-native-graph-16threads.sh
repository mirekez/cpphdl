#!/usr/bin/env bash
set -euo pipefail
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/build.sh" run cpphdl-native-graph-16threads "$@"
