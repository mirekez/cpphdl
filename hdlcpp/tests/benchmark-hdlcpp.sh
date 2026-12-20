#!/usr/bin/env bash
# Print only the converter path on stdout so callers can capture it before timing.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
output="$repo/build/benchmark-tools/hdlcpp"

if [[ -n ${HDLCPP:-} ]]; then
    candidates=("$HDLCPP")
elif [[ ${1:-} == --from-source ]]; then
    candidates=()
else
    candidates=("$repo/build/hdlcpp/hdlcpp" "$repo/build/hdlcpp/Release/hdlcpp"
                "$repo/build-hdlcpp/hdlcpp" "$repo/build-hdlcpp/Release/hdlcpp"
                "$repo/hdlcpp/build/hdlcpp" "$repo/hdlcpp/build/Release/hdlcpp" hdlcpp)
    if [[ ${1:-} == --lookup ]]; then candidates+=("$output/hdlcpp"); fi
fi
for candidate in "${candidates[@]}"; do
    if executable=$(type -P -- "$candidate") && [[ -f "$executable" && -x "$executable" ]]; then
        realpath -- "$executable"
        exit 0
    fi
done
if [[ -n ${HDLCPP:-} ]]; then
    printf 'HDLCPP must name an executable, got %s\n' "$HDLCPP" >&2
    exit 1
fi
if [[ ${1:-} == --lookup ]]; then
    echo 'Missing HDLCPP. Run .build_all.sh or set HDLCPP.' >&2
    exit 1
fi

# The root build can have CPPHDL_BUILD_HDLCPP disabled. Keep its CMake
# configuration separate and serialize setup across concurrent benchmarks.
mkdir -p "$output"
exec 8>"$output/.lock"
flock 8
if [[ ! -f "$repo/hdlcpp/slang/CMakeLists.txt" ]]; then
    bash "$repo/hdlcpp/setup_slang.sh" >&2
fi
if [[ -d "$repo/.conda/bin" ]]; then
    export PATH="$repo/.conda/bin:$PATH"
fi
compiler=${CPPHDL_CXX:-$(type -P clang++ || type -P c++)} || {
    echo 'Building HDLCPP requires a C++23 compiler. Set CPPHDL_CXX.' >&2
    exit 1
}
printf '+ build-hdlcpp (log: %s/build.log)\n' "$output" >&2
if ! {
    cmake -S "$repo/hdlcpp" -B "$output" -G 'Unix Makefiles' \
        -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_COMPILER=$compiler" \
        '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG -g0' &&
    cmake --build "$output" --target hdlcpp --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"
} > "$output/build.log" 2>&1; then
    tail -40 "$output/build.log" >&2
    exit 1
fi
printf '%s\n' "$output/hdlcpp"
