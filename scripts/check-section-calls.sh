#!/usr/bin/env bash
# Execute the cross-compiled objects from check-sections.sh without target libc.
set -euo pipefail
cd "$(dirname "$0")/.."
for arch in aarch64 riscv64; do
    flags=()
    if [[ $arch == riscv64 ]]; then
        flags=(-march=rv64imfd -mabi=lp64d)
    fi
    clang "--target=$arch-linux-gnu" "${flags[@]}" -fuse-ld=lld \
        -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
        -DCROSS_ENTRY -Wl,-e,_start tests/section_calls.c "target/$arch-branch_sum.o" \
        "target/$arch-group.o" "target/$arch-numeric.o" -o "target/$arch-section-calls"
    "qemu-$arch" "target/$arch-section-calls"
    echo "$arch binary MIR recursive, mixed scalar and numeric calls passed"
done
