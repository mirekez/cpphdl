#!/usr/bin/env bash
set -euo pipefail
cxx="${5:-${CXX:-c++}}"

cpphdl="$1"
include_dir="$2"
source_dir="$3"
stdcxxexp_library="${4:-}"
link_options=()
[[ -n "$stdcxxexp_library" ]] && link_options+=("$stdcxxexp_library")
build_root="$(mktemp -d)"
trap 'rm -rf "$build_root"' EXIT
tested_sources=
for mode in --optimize-combs --optimize-combs-l1; do
  for collection in direct serialized; do
    build_dir="$build_root/${mode#--}/$collection"
    mkdir -p "$build_dir"
    load_options=()
    if [[ "$collection" == serialized ]]; then
        metadata="$build_root/${mode#--}.bin"
        "$cpphdl" "$mode" WorkMutationRoot --optimize-combs-collect="$metadata" \
            "$source_dir/WorkMutationSeed.cc" -- -w -I"$source_dir" -I"$include_dir"
        load_options+=(--optimize-combs-load="$metadata")
    fi
    "$cpphdl" "$mode" WorkMutationRoot "${load_options[@]}" \
        --generated-dir="$build_dir" \
        "$source_dir/WorkMutationSeed.cc" -- \
        -w -I"$source_dir" -I"$include_dir"

    # Include the declaration header, not a stale same-named specialization.
    internal="$build_dir/WorkMutationRoot_optimized_combs_internal.h"
    grep -q '#include ".*WorkMutation.h"' "$internal"
    if grep -q '#include ".*WorkMutationRoot.h"' "$internal"; then
        echo "Unexpected WorkMutationRoot.h include in $internal" >&2
        exit 1
    fi

    # Keep artifacts outside the source directories so the comparison covers
    # every generated header and translation unit, including added files.
    if [[ -n "$tested_sources" ]] && diff -qr "$tested_sources" "$build_dir" >/dev/null; then
        continue
    fi

    for optimization in -O0 -O2; do
        "$cxx" -std=c++23 "$optimization" -g0 -w -I"$build_dir" -I"$source_dir" \
            -I"$include_dir" "$source_dir/WorkMutationRun.cc" "$build_dir"/*.cpp \
            "${link_options[@]}" -o "$build_root/run"
        "$build_root/run"
    done
    tested_sources="$build_dir"
  done
done
