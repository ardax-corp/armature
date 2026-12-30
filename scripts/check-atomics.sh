#!/usr/bin/env bash
# Run after check-sections.sh. Only the atomic object requires RISC-V A.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
LC_ALL=C python3 -B testing/atomic_check.py
host=$(uname -m)
cc -O2 -Wall -Wextra -Werror -pthread tests/atomics.c "target/$host-atomic-calls.o" \
    "target/$host-atomics.o" -o target/atomic-threads
target/atomic-threads
c++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread tests/platform_atomics.cpp \
    "target/$host-atomic-calls.o" "target/$host-atomics.o" -o target/platform-atomics
target/platform-atomics
echo "$host concurrent compare-exchange and fetch-add passed"
for arch in aarch64 riscv64; do
    flags=()
    if [[ $arch == riscv64 ]]; then flags=(-march=rv64imfd -mabi=lp64d); fi
    clang "--target=$arch-linux-gnu" "${flags[@]}" -fuse-ld=lld \
        -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
        -DCROSS_ENTRY -Wl,-e,_start tests/atomics.c "target/$arch-atomic-calls.o" \
        "target/$arch-atomics.o" -o "target/$arch-atomic-check"
    "qemu-$arch" "target/$arch-atomic-check"
    echo "$arch atomic word operations passed"
done
readelf -A target/riscv64-atomic-check | grep -F '_a2p1_'
