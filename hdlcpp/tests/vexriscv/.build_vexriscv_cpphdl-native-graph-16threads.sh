#!/usr/bin/env bash
set -euo pipefail
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/build.sh" build cpphdl-native-graph-16threads "$@"
