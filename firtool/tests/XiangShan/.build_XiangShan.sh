#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

usage() {
  printf '%s\n' "Usage: $0 [verilator|plain|optimize-combs|native-graph|all] [--run-tests]"
}

backend=both
run_tests=0
for arg in "$@"; do
  case "$arg" in
    --help|-h) usage; exit 0 ;;
    --run-tests) run_tests=1 ;;
    verilator|plain|optimize-combs|native-graph|all)
      [[ "$backend" == both ]] || die "select one backend"
      backend=$arg ;;
    *) usage >&2; die "unknown argument: $arg" ;;
  esac
done
case "$backend" in
  both) backends=(verilator plain) ;;
  all) backends=(verilator plain optimize-combs native-graph) ;;
  *) backends=("$backend") ;;
esac

xs_jobs=${XIANGSHAN_BUILD_JOBS:-1}
cpphdl_jobs=${CPPHDL_BUILD_JOBS:-1}
firtool_jobs=${CPPHDL_FIRTOOL_JOBS:-1}
positive_integer XIANGSHAN_BUILD_JOBS "$xs_jobs"
positive_integer CPPHDL_BUILD_JOBS "$cpphdl_jobs"
positive_integer CPPHDL_FIRTOOL_JOBS "$firtool_jobs"
if [[ -n "${JAVA_HOME:-}" ]]; then
  [[ -x "$JAVA_HOME/bin/java" ]] || die "JAVA_HOME must point to a JDK 17 installation"
  export PATH="$JAVA_HOME/bin:$PATH"
fi
need java
java_version=$(java -version 2>&1) || die "could not run java -version"
if [[ ! $java_version =~ version[[:space:]]\"(([0-9]+)[^\"]*)\" ]]; then
  die "could not read the Java version. XiangShan requires Java 17 or newer."
fi
java_major=${BASH_REMATCH[2]}
if ((java_major < 17)); then
  die "XiangShan requires Java 17 or newer, but found Java ${BASH_REMATCH[1]}"
fi
need git make cmake curl python3 flock time readelf
if [[ -z ${CXX:-} ]]; then
  if command -v clang++ >/dev/null; then
    CXX=clang++
  elif [[ -x "$cpphdl_root/.conda/bin/clang++" ]]; then
    CXX="$cpphdl_root/.conda/bin/clang++"
  else
    CXX=c++
  fi
fi
compiler=$(command -v "$CXX") || die "C++ compiler not found: $CXX"
# Keep the driver name, since clang and clang++ can point to the same binary.
CXX=$(realpath -s "$compiler")
export CXX
for mode in "${backends[@]}"; do
  case "$mode" in
    verilator) need verilator ;;
    optimize-combs|native-graph) [[ -z ${CPPHDL_TOOL:-} || -x "$cpphdl_tool" ]] || die "CPPHDL_TOOL is not executable" ;;
  esac
done

mkdir -p "$build_root/tools" "$build_root/workload"
exec {build_lock}>"$build_root/build.lock"
flock "$build_lock"

printf '\n==> Build jobs (XiangShan and Mill %s, C++HDL %s, exporter %s, graph partitions %s), simulation threads %s\n' \
  "$xs_jobs" "$cpphdl_jobs" "$firtool_jobs" "${CPPHDL_GRAPH_JOBS:-1}" "$sim_threads"
"$test_root/.build_XiangShan_workload.sh"

fetch_pinned() {
  local dir=$1 repo=$2 commit=$3
  if [[ ! -e "$dir/.git" ]]; then
    [[ ! -e "$dir" && ! -L "$dir" ]] || die "$dir already exists"
    local staging
    staging=$(mktemp -d "$build_root/tools/fetch.XXXXXX")
    if ! (
      set -e
      git init -q "$staging" &&
      git -C "$staging" remote add origin "$repo" &&
      git -C "$staging" fetch --depth 1 origin "$commit" &&
      git -C "$staging" checkout -q --detach FETCH_HEAD
    ); then
      rm -rf -- "$staging"
      die "could not fetch $commit from $repo"
    fi
    mv -- "$staging" "$dir"
  fi
  [[ $(git -C "$dir" rev-parse HEAD) == "$commit" ]] || die "$dir must be at $commit"
}

apply_once() {
  local repository=$1 patch=$2
  if ! git -C "$repository" apply --reverse --check "$patch" 2>/dev/null; then
    git -C "$repository" apply "$patch"
  fi
}

printf '\n==> Prepare pinned XiangShan source\n'
fetch_pinned "$xs_root" https://github.com/OpenXiangShan/XiangShan.git "$xs_commit"
# The benchmark builds its own workload, so ready-to-run binaries are unnecessary.
git -C "$xs_root" submodule update --init --depth 1 --jobs "$xs_jobs" \
  rocket-chip difftest huancun fudian utility yunsuan coupledL2 openLLC src/main/resources/aia
git -C "$xs_root/rocket-chip" submodule update --init --depth 1 cde hardfloat
git -C "$xs_root/openLLC" submodule update --init --depth 1 openNCB

# The local benchmark builds its own image and runs without an ISA reference.
heap_patch="$test_root/xiangshan_java_heap.patch"
# The heap patch also applies to checkouts that already have the original patch.
if ! git -C "$xs_root" apply --reverse --check "$heap_patch" 2>/dev/null; then
  apply_once "$xs_root" "$test_root/xiangshan_cpphdl.patch"
  apply_once "$xs_root" "$heap_patch"
fi
apply_once "$xs_root" "$test_root/xiangshan_build_jobs.patch"

if ! command -v mill >/dev/null; then
  mill_version=$(<"$xs_root/.mill-version")
  mill_bin="$build_root/tools/bin/mill"
  if [[ ! -x "$mill_bin" ]]; then
    mkdir -p "$(dirname "$mill_bin")"
    mill_url="https://repo.maven.apache.org/maven2/com/lihaoyi/mill-dist/$mill_version/mill-dist-$mill_version.jar"
    curl --fail --location --silent --show-error --retry 3 "$mill_url" -o "$mill_bin.part"
    install -m755 "$mill_bin.part" "$mill_bin"
    rm -- "$mill_bin.part"
  fi
  export PATH="$(dirname "$mill_bin"):$PATH"
fi
export COURSIER_REPOSITORIES=${COURSIER_REPOSITORIES:-https://repo.maven.apache.org/maven2}
export NOOP_HOME="$xs_root"
export JAVA_TOOL_OPTIONS=${JAVA_TOOL_OPTIONS:--Xmx3g -XX:ActiveProcessorCount=4}
export XIANGSHAN_JAVA_HEAP=${XIANGSHAN_JAVA_HEAP:-9G}

xs_make=(make -C "$xs_root" -j"$xs_jobs" CONFIG=MinimalConfig NUM_CORES=1
  XIANGSHAN_BUILD_JOBS="$xs_jobs"
  XIANGSHAN_BASIC_DIFF=1 DISABLE_PERF=1 DISABLE_ALWAYSDB=1 WITH_CHISELDB=0 WITH_CONSTANTIN=0
  IMAGE_GZ_COMPRESS=0 NO_ZSTD_COMPRESSION=1)
elaboration_log="$build_root/elaboration.log"
printf '\n==> Elaborate XiangShan MinimalConfig to FIRRTL (Java %s, heap %s)\n' \
  "$java_major" "$XIANGSHAN_JAVA_HEAP"
if ! "${xs_make[@]}" sim-firrtl 2>&1 | tee "$elaboration_log"; then
  if grep -Eq 'java\.lang\.OutOfMemoryError: (GC overhead limit exceeded|Java heap space)' "$elaboration_log"; then
    die "XiangShan elaboration exhausted the $XIANGSHAN_JAVA_HEAP Java heap. Increase XIANGSHAN_JAVA_HEAP if more memory is available. See $elaboration_log"
  fi
  die "XiangShan elaboration failed. See $elaboration_log"
fi
fir="$xs_root/build/rtl/SimTop.fir"
[[ -s "$fir" ]] || die "upstream elaboration did not produce $fir"

install_exporter() {
  if [[ -n "${CPPHDL_FIRTOOL:-}" ]]; then
    [[ -x "$exporter" ]] || die "CPPHDL_FIRTOOL is not executable"
    return
  fi
  local patch="$firtool_root/firrtl_cpphdl.patch"
  local circt_commit patch_digest circt
  circt_commit=$(python3 "$firtool_root/check_versions.py" --print-version circt)
  read -r patch_digest _ < <(sha256sum "$patch")
  circt="$build_root/tools/circt-${circt_commit:0:12}-${patch_digest:0:16}"
  fetch_pinned "$circt" https://github.com/llvm/circt.git "$circt_commit"
  apply_once "$circt" "$patch"
  "$firtool_root/.bootstrap_circt_sdk.sh" "$sdk"
  cmake -S "$test_root/firtool" -B "$(dirname "$exporter")" -DCMAKE_BUILD_TYPE=Release \
    -DCIRCT_SOURCE_DIR="$circt" -DLLVM_DIR="$sdk/lib/cmake/llvm" \
    -DMLIR_DIR="$sdk/lib/cmake/mlir" -DCIRCT_DIR="$sdk/lib/cmake/circt"
  cmake --build "$(dirname "$exporter")" --parallel "$firtool_jobs"
}

generate_cpphdl() {
  if [[ -s "$generated/SimTop.h" && "$generated/CMakeLists.txt" -nt "$fir" &&
        "$generated/CMakeLists.txt" -nt "$exporter" &&
        "$generated/CMakeLists.txt" -nt "$test_root/prepare_model.py" ]]; then
    return
  fi
  printf '\n==> Export the XiangShan SimTop FIRRTL to C++HDL\n'
  local stage
  stage=$(mktemp -d "$build_root/generated.XXXXXX")
  if ! "$exporter" --split-cpphdl --disable-annotation-unknown --mlir-disable-threading -O=release \
      -o="$stage" "$fir" 2>&1 | tee "$build_root/export.log"; then
    rm -rf -- "$stage"
    die "XiangShan C++HDL export failed (see $build_root/export.log)"
  fi
  if ! python3 "$test_root/prepare_model.py" externals "$stage"; then
    rm -rf -- "$stage"
    die "could not bind XiangShan simulation models"
  fi
  rm -rf -- "$generated"
  mv -- "$stage" "$generated"
}

generated="$build_root/generated"
model_ready=0
cpphdl_ready=0
for mode in "${backends[@]}"; do
  if [[ $mode == optimize-combs || $mode == native-graph ]] && (( ! cpphdl_ready )); then
    if [[ -z ${CPPHDL_TOOL:-} ]]; then
      printf '\n==> Build the repository C++HDL tool\n'
      tool_build="$cpphdl_root/build"
      if [[ ! -f "$tool_build/CMakeCache.txt" ]]; then
        cmake -S "$cpphdl_root" -B "$tool_build" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCPPHDL_BUILD_LIB_TESTS=OFF
      fi
      cmake --build "$tool_build" --target cpphdl --parallel "$cpphdl_jobs"
    fi
    [[ -x "$cpphdl_tool" ]] || die "missing C++HDL tool at $cpphdl_tool"
    cpphdl_ready=1
  fi
  case "$mode" in
    verilator)
      difftest_root="$xs_root/difftest"
      difftest_opt_patch="$test_root/difftest_opt_slow.patch"
      # The optimization patch uses the patched sync commands as context.
      if ! git -C "$difftest_root" apply --reverse --check "$difftest_opt_patch" 2>/dev/null; then
        apply_once "$difftest_root" "$test_root/difftest_cpphdl.patch"
        apply_once "$difftest_root" "$difftest_opt_patch"
      fi
      if [[ ! -x "$stock_firtool" ]]; then
        [[ -z "${XIANGSHAN_FIRTOOL:-}" ]] || die "XIANGSHAN_FIRTOOL is not executable"
        "$firtool_root/.bootstrap_circt_sdk.sh" "$sdk"
      fi
      export XIANGSHAN_FIRTOOL=$(realpath "$stock_firtool")
      verilator_dir="$optimized_root/verilator"
      mkdir -p "$verilator_dir"
      compiler_stamp="$verilator_dir/compiler"
      obj_dir="$verilator_dir/obj"
      if [[ ! -f "$compiler_stamp" || $(<"$compiler_stamp") != "$CXX" ]]; then
        # GNU Make does not track compiler changes. Keep the generated RTL and C++.
        if [[ -d "$obj_dir" ]]; then
          rm -f -- "$obj_dir"/*.o "$obj_dir"/*.a "$obj_dir"/*.gch "$obj_dir"/*.pch
          if [[ -f "$obj_dir/VSimTop.mk" ]]; then
            touch "$obj_dir/VSimTop.mk"
          fi
        fi
        printf '%s\n' "$CXX" > "$compiler_stamp"
      elif ! has_static_cxx_runtime "$verilator_dir/emu" verilator; then
        # Make the outer and inner rules relink a previous emulator from its objects.
        for dependency in "$obj_dir/VSimTop.mk" "$obj_dir/VSimTop__ALL.a"; do
          if [[ -f "$dependency" ]]; then touch "$dependency"; fi
        done
      fi
      # Resolve any atomic calls from the compiler's archive first. Drop the
      # shared -latomic added by Verilator when no references remain.
      atomic_archive=$("$CXX" -print-file-name=libatomic.a)
      atomic_ldlibs=()
      if [[ -f "$atomic_archive" ]]; then
        atomic_ldlibs=('USER_LDLIBS=-Wl,-l:libatomic.a')
      fi
      printf '\n==> Build the upstream XiangShan Verilator emulator with %s -O2\n' "$CXX"
      "${xs_make[@]}" emu EMU="$verilator_dir/emu" EMU_DIR="$verilator_dir/obj" EMU_THREADS="$sim_threads" \
        EMU_OPTIMIZE=-O2 OPT_FAST=-O2 OPT_SLOW=-O2 OPT_GLOBAL=-O2 CXX="$CXX" LINK="$CXX" \
        'USER_LDFLAGS=-static-libstdc++ -static-libgcc -Wl,--as-needed' "${atomic_ldlibs[@]}" \
        2>&1 | tee "$build_root/verilator-build.log"
      ;;
    *)
      if (( ! model_ready )); then
        install_exporter
        generate_cpphdl
        model_ready=1
      fi
      "$test_root/.build_XiangShan_cpphdl-common.sh" "$mode" "$generated"
      ;;
  esac
  has_static_cxx_runtime "$(simulator_path "$mode")" "$mode" || die "$mode simulator lacks a static compiler runtime"
done

if ((run_tests)); then
  flock -s "$build_lock"
  exec {workload_lock}<>"$build_root/workload/build.lock"
  flock -s "$workload_lock"
  for mode in "${backends[@]}"; do
    "$test_root/.run_XiangShan.sh" "$mode"
  done
fi
