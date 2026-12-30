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
        -Wl,-e,run_module tests/module.c target/layout-check.c "target/$arch-module.o" -o "target/$arch-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,checked_shift tests/traps.c "target/$arch-traps.o" "target/$arch-sites.o" -o "target/$arch-traps-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_void tests/void.c "target/$arch-void.o" -o "target/$arch-void-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_data tests/data.c "target/$arch-data.o" -o "target/$arch-data-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_floating tests/floating.c "target/$arch-floating.o" -o "target/$arch-floating-linked"
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_records tests/records.c "target/$arch-records.o" -o "target/$arch-records-linked"
    "${compiler[@]}" -nostdlib -static -Wl,-e,mul_step "target/$arch-limbs.o" -o "target/$arch-limbs-linked"
    "${compiler[@]}" -nostdlib -static -Wl,-e,mix32 "target/$arch-vector.o" -o "target/$arch-vector-linked"
    if [[ $arch != riscv64 ]]; then
        "${compiler[@]}" -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
            -Wl,-e,run_vector_value tests/vector_value.c "target/$arch-vector.o" -o "target/$arch-vector-value-linked"
    fi
    if [[ $arch == riscv64 ]] && command -v qemu-riscv64 >/dev/null; then
        "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
            -Wl,-e,_start tests/boxing.S tests/floating.c "target/$arch-floating.o" \
            tests/records.c "target/$arch-records.o" -o target/riscv64-boxing
        qemu-riscv64 target/riscv64-boxing
        echo "RV64 floating-point and NaN-boxing checks passed under QEMU"
    fi
done
readelf -A target/riscv64-linked
python3 -B tests/linked.py target
