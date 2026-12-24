#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/.XiangShan-common.sh"

target=(-march=rv64imac -mabi=lp64 -mcmodel=medany)
cross_compile=${CROSS_COMPILE:-}
if [[ -z $cross_compile ]]; then
  prefixes=()
  if [[ -n ${RISCV_HOME:-} ]]; then
    prefixes+=("$RISCV_HOME/bin/riscv64-unknown-elf-" "$RISCV_HOME/bin/riscv32-unknown-elf-")
  fi
  for prefix in "${prefixes[@]}" riscv64-unknown-elf- riscv32-unknown-elf-; do
    command -v "${prefix}gcc" >/dev/null &&
      command -v "${prefix}objcopy" >/dev/null &&
      command -v "${prefix}objdump" >/dev/null || continue
    # Some riscv32-prefixed toolchains can also emit RV64 code.
    if "${prefix}gcc" "${target[@]}" -x assembler -c -o /dev/null - <<< 'ld a0, 0(sp)' 2>/dev/null; then
      cross_compile=$prefix
      break
    fi
  done
  [[ -n $cross_compile ]] || die "no RV64 bare-metal GCC and binutils found; set RISCV_HOME or CROSS_COMPILE"
fi
need "${cross_compile}gcc" "${cross_compile}objcopy" "${cross_compile}objdump" flock
printf 'XiangShan workload compiler: %s\n' "$(command -v "${cross_compile}gcc")"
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
  "${cross_compile}gcc" -O2 "${target[@]}" \
    -ffreestanding -nostdlib -nostartfiles -Wall -Wextra -I"$workload" \
    "${defines[@]}" -T "$workload/link.ld" "$workload/start.S" \
    "$firtool_root/rocket64_mmul.c" "$workload/uart.c" -o "$stage/workload.elf"
  "${cross_compile}objcopy" -O binary "$stage/workload.elf" "$stage/workload.bin"
  "${cross_compile}objdump" -d "$stage/workload.elf" > "$stage/workload.dump"
  for extension in elf dump bin; do
    mv -- "$stage/workload.$extension" "$workload_base.$extension"
  done
done
