#!/usr/bin/env bash
# Link a C test double with an Armature object and run it without a target sysroot.
set -euo pipefail
arch=$1
output=$2
shift 2
args=(-O2 -Wall -Wextra -Werror "$@" -o "$output")
case "$arch" in
    x86_64)
        cc "${args[@]}"
        exec "$output"
        ;;
    riscv64) args+=(-march=rv64imfd -mabi=lp64d) ;;
    aarch64) ;;
    *) echo "Unsupported test target $arch" >&2; exit 1 ;;
esac
clang --target="$arch-linux-gnu" -fuse-ld=lld -ffreestanding -fno-stack-protector \
    -nostdlib -static -Wl,-e,_start tests/linux_start.S "${args[@]}"
exec "qemu-$arch" "$output"
