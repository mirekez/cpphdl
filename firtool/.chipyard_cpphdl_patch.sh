#!/usr/bin/env bash
set -euo pipefail

script_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
chipyard_root=${1:-"$script_dir/chipyard"}
chipyard_root=$(cd "$chipyard_root" && pwd -P)
chipyard_patch="$script_dir/chipyard_cpphdl.patch"
firrtl_patch="$script_dir/firrtl_cpphdl.patch"
circt_commit=$(python3 "$script_dir/check_versions.py" --print-version circt)
circt_repo=${CIRCT_CPPHDL_REPO_URL:-https://github.com/llvm/circt.git}
circt_dir=${CIRCT_CPPHDL_SOURCE_DIR:-"$chipyard_root/tools/circt-cpphdl"}

step() { printf '\n==> %s\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

has_cpphdl_exporter() {
  local repo=$1
  # Existing SDK checkouts may retain the previous mixed-case source names.
  local headers=("$repo/include/circt/Conversion"/Export[Cc]pp[Hh][Dd][Ll].h)
  local sources=("$repo/lib/Conversion"/Export[Cc]pp[Hh][Dd][Ll]/Export[Cc]pp[Hh][Dd][Ll].cpp)
  [[ -f "${headers[0]}" && -f "${sources[0]}" && -f "$repo/tools/firtool/firtool.cpp" ]] &&
    grep -qF '"split-cpphdl"' "$repo/tools/firtool/firtool.cpp"
}

[[ -f "$chipyard_root/build.sbt" ]] || die "$chipyard_root is not a Chipyard checkout"
for patch in "$chipyard_patch" "$firrtl_patch" \
    "$script_dir/chipyard_cpphdl_options.patch" \
    "$script_dir/chipyard_cpphdl_firtool_zlib.patch" \
    "$script_dir/chipyard_cpphdl_graph_runtime.patch" \
    "$script_dir/chipyard_cpphdl_graph_options.patch" \
    "$script_dir/firrtl_cpphdl_real_params.patch"; do
  [[ -f "$patch" ]] || die "missing $patch"
done
[[ "${CIRCT_CPPHDL_COMMIT:-$circt_commit}" == "$circt_commit" ]] ||
  die "CIRCT_CPPHDL_COMMIT must equal locked revision $circt_commit"
python3 "$script_dir/check_versions.py" "$chipyard_root" --quiet
if [[ -e "$circt_dir" || -L "$circt_dir" ]]; then
  python3 "$script_dir/check_versions.py" "$circt_dir" --component circt --quiet
fi
sdk=${CPPHDL_CIRCT_PREFIX:-"$chipyard_root/tools/circt-cpphdl-sdk"}
if [[ -e "$sdk" || -L "$sdk" ]]; then
  python3 "$script_dir/check_versions.py" "$sdk" --component sdk --quiet
fi

apply_once() {
  local repo=$1 patch=$2 label=$3
  local top prefix
  top=$(git -C "$repo" rev-parse --show-toplevel) || die "$repo is not in a Git checkout"
  prefix=$(git -C "$repo" rev-parse --show-prefix)
  # Apply from the owning root: git apply from an embedded tree can skip every
  # path and report success. Prefix paths without weakening git's atomic checks.
  local -a apply=(git -C "$top" apply)
  if [[ -n "$prefix" ]]; then apply+=(--directory="${prefix%/}"); fi
  if "${apply[@]}" --check "$patch" 2>/dev/null; then
    "${apply[@]}" "$patch"
    echo "applied $label patch"
  elif "${apply[@]}" --reverse --check "$patch" 2>/dev/null; then
    echo "$label patch is already applied"
  elif [[ "$label" == Chipyard ]] &&
       "${apply[@]}" --check "$script_dir/chipyard_cpphdl_backends.patch" 2>/dev/null; then
    "${apply[@]}" "$script_dir/chipyard_cpphdl_backends.patch"
    echo "upgraded Chipyard C++HDL backend build scripts"
  elif [[ "$label" == Chipyard ]] &&
       [[ -x "$repo/scripts/build-cpphdl-rocket64-graph.sh" ]] &&
       grep -qF 'CPPHDL_BACKEND' "$repo/scripts/build-cpphdl-rocket64.sh" &&
       [[ -x "$repo/scripts/build-cpphdl-rocket64.sh" ]] &&
       [[ -f "$repo/tools/firtool-cpphdl/runtime/CMakeLists.txt" ]] &&
       grep -qF 'CPPHDL_USE_OPTIMIZED_PCH' \
         "$repo/tools/firtool-cpphdl/runtime/CMakeLists.txt" &&
       grep -qF 'CPPHDL_BUILD_JOBS:-2' \
         "$repo/scripts/build-cpphdl-rocket64.sh"; then
    echo "$label patch is already applied (with local extensions)"
  elif [[ "$label" == firtool ]] && has_cpphdl_exporter "$repo"; then
    echo "$label patch is already applied (with local extensions)"
  else
    die "$label patch does not apply cleanly in $repo"
  fi
}

# Keep downloaded tools and generated models out of the shared checkout's
# untracked-file list without changing its tracked ignore rules.
exclude=$(git -C "$chipyard_root" rev-parse --path-format=absolute --git-path info/exclude)
exclude_prefix=$(git -C "$chipyard_root" rev-parse --show-prefix)
mkdir -p "$(dirname -- "$exclude")"
touch "$exclude"
for pattern in /cpphdl-build/ /tools/circt-cpphdl/ /tools/circt-cpphdl-sdk/ /tools/firtool-cpphdl/build/; do
  pattern="/${exclude_prefix}${pattern#/}"
  if ! grep -qxF "$pattern" "$exclude"; then
    printf '\n%s\n' "$pattern" >> "$exclude"
  fi
done

step "Apply Chipyard C++HDL integration"
# Migrate only the legacy partition command before checking the layered patches.
graph_script="$chipyard_root/scripts/build-cpphdl-rocket64-graph.sh"
if [[ -f "$graph_script" ]] && grep -qF 'python3 "$partition_tool" --source' "$graph_script"; then
  sed -i -e 's|$cpphdl_root/firtool/graph_partitions.py|$(dirname "$cpphdl_tool")/cpphdl-graph-partitions|' \
    -e 's/-f "$partition_tool"/-x "$partition_tool"/' \
    -e 's/^python3 "$partition_tool" --source/"$partition_tool" --source/' "$graph_script"
fi
apply_once "$chipyard_root" "$chipyard_patch" Chipyard
apply_once "$chipyard_root" "$script_dir/chipyard_cpphdl_options.patch" "Chipyard runtime options"
apply_once "$chipyard_root" "$script_dir/chipyard_cpphdl_firtool_zlib.patch" "Chipyard firtool zlib linkage"
apply_once "$chipyard_root" "$script_dir/chipyard_cpphdl_graph_runtime.patch" "Chipyard graph compiler runtime"
apply_once "$chipyard_root" "$script_dir/chipyard_cpphdl_graph_options.patch" "Chipyard graph options"

step "Reuse or fetch pinned CIRCT/firtool sources"
if [[ ! -e "$circt_dir/.git" ]]; then
  [[ ! -e "$circt_dir" ]] || die "$circt_dir exists but is not a Git checkout"
  mkdir -p "$(dirname "$circt_dir")"
  git init "$circt_dir"
  git -C "$circt_dir" remote add origin "$circt_repo"
  git -C "$circt_dir" fetch --depth=1 origin "$circt_commit"
  git -C "$circt_dir" checkout --detach FETCH_HEAD
fi
python3 "$script_dir/check_versions.py" "$circt_dir" --component circt --quiet
if [[ -n "$(git -C "$circt_dir" status --porcelain)" ]]; then
  if ! git -C "$circt_dir" apply --reverse --check "$firrtl_patch" 2>/dev/null; then
    if ! has_cpphdl_exporter "$circt_dir"; then
      die "$circt_dir has unrelated local changes"
    fi
    echo "using locally extended firtool C++HDL exporter"
  fi
fi

step "Apply direct firtool-to-C++HDL exporter"
apply_once "$circt_dir" "$firrtl_patch" firtool
apply_once "$circt_dir" "$script_dir/firrtl_cpphdl_real_params.patch" "firtool real parameters"

step "Prepare matching prebuilt CIRCT SDK"
export CPPHDL_CIRCT_PREFIX=${CPPHDL_CIRCT_PREFIX:-"$chipyard_root/tools/circt-cpphdl-sdk"}
"$script_dir/.bootstrap_circt_sdk.sh" "$CPPHDL_CIRCT_PREFIX"

step "Build patched firtool"
export PATH="$chipyard_root/.conda-env/bin:$PATH"
export RISCV=${RISCV:-"$chipyard_root/.conda-env/riscv-tools"}
if [[ "${CHIPYARD_CPPHDL_SKIP_BUILD:-0}" != 1 ]]; then
  CIRCT_CPPHDL_SOURCE_DIR="$circt_dir" \
    CPPHDL_FIRTOOL_BUILD_DIR="${CPPHDL_FIRTOOL_BUILD_DIR:-$chipyard_root/tools/firtool-cpphdl/build}" \
    JOBS="${CPPHDL_FIRTOOL_JOBS:-1}" \
    "$chipyard_root/scripts/build-firtool-cpphdl.sh"
else
  echo "skipped firtool build (CHIPYARD_CPPHDL_SKIP_BUILD=1)"
fi

step "Installation complete"
echo "Patched firtool: ${CPPHDL_FIRTOOL_BUILD_DIR:-$chipyard_root/tools/firtool-cpphdl/build}/firtool-cpphdl"
echo "C++HDL build: $script_dir/.build_rocket64_cpphdl.sh"
echo "C++HDL run: $script_dir/.run_rocket64_cpphdl.sh"
echo "Build-and-run validation: $script_dir/.build_chipyard.sh"
