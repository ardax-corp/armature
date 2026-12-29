#!/usr/bin/env bash
# Run after scripts/test.sh. No target libc, headers or startup files needed.
set -euo pipefail
cd "$(dirname "$0")/.."
for arch in x86_64 aarch64 riscv64; do
    if [[ -n ${ZIG:-} ]]; then
        compiler=("$ZIG" cc -target "$arch-linux-gnu")
    else
        compiler=(clang "--target=$arch-linux-gnu" -fuse-ld=lld)
    fi
    # Match the emulator's ISA. A distribution's default RISC-V
    # CPU can enable Zba (e.g. sh2add) or other unsupported instructions.
    # F and D select the double-float ABI and scalar floating-point instructions.
    if [[ $arch == riscv64 ]]; then
        if [[ -n ${ZIG:-} ]]; then
            compiler+=(-mcpu=generic_rv64+m+f+d)
        else
            compiler+=(-march=rv64imfd -mabi=lp64d)
        fi
    fi
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_module tests/module.c "target/$arch-module.o" -o "target/$arch-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,checked_shift tests/traps.c "target/$arch-traps.o" -o "target/$arch-traps-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_floating tests/floating.c "target/$arch-floating.o" -o "target/$arch-floating-linked"
done
readelf -A target/riscv64-linked
python3 tests/linked.py target
