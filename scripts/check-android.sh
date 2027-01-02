#!/usr/bin/env bash
# Run after scripts/test.sh objects has built the shared data fixture driver.
set -euo pipefail
cd "$(dirname "$0")/.."
for triple in aarch64-linux-android x86_64-linux-android; do
    prefix="target/$triple"
    target/emit-data "$triple" >"$prefix-data.o"
    clang --target="${triple}28" -O2 -ffreestanding -fPIC -fno-stack-protector \
        -c tests/data.c -o "$prefix-c.o"
    ld.lld -shared -z defs -z text -z max-page-size=16384 \
        "$prefix-data.o" "$prefix-c.o" -o "$prefix.so"
    python3 tests/elf_shared.py "$prefix.so" "$triple"
done
