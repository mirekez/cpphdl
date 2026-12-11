#!/usr/bin/env bash
set -euo pipefail
BENCH_THREADS=8 exec bash "$(dirname -- "${BASH_SOURCE[0]}")/build.sh" compare "$@"
