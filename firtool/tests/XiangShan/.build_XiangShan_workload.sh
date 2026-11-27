#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

cross_compile=${CROSS_COMPILE:-riscv64-unknown-elf-}
need "${cross_compile}gcc" "${cross_compile}objcopy" "${cross_compile}objdump" flock
workload="$test_root/workload"
mkdir -p "$build_root/workload"
exec {workload_lock}>"$build_root/workload/build.lock"
flock "$workload_lock"
stage=$(mktemp -d "$build_root/workload/build.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT

for size in short full; do
  select_workload "$size"
  defines=()
  if [[ $size == short ]]; then
    defines=(-DROCKET64_MMUL_SHORT)
  fi
  printf 'Build XiangShan matrix workload (%s, -O2)\n' "$workload_dimensions"
  "${cross_compile}gcc" -O2 -march=rv64imac -mabi=lp64 -mcmodel=medany \
    -ffreestanding -nostdlib -nostartfiles -Wall -Wextra -I"$workload" \
    "${defines[@]}" -T "$workload/link.ld" "$workload/start.S" \
    "$firtool_root/rocket64_mmul.c" "$workload/uart.c" -o "$stage/workload.elf"
  "${cross_compile}objcopy" -O binary "$stage/workload.elf" "$stage/workload.bin"
  "${cross_compile}objdump" -d "$stage/workload.elf" > "$stage/workload.dump"
  for extension in elf dump bin; do
    mv -- "$stage/workload.$extension" "$workload_base.$extension"
  done
done
