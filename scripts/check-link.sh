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
    "${compiler[@]}" -O2 -ffreestanding -fno-stack-protector -nostdlib -static \
        -Wl,-e,run_module tests/module.c "target/$arch-module.o" -o "target/$arch-linked"
done
python3 tests/linked.py target
