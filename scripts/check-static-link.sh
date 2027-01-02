#!/usr/bin/env bash
# Link objects that use libc functions with a static glibc. It selects memcpy
# at startup (STT_GNU_IFUNC), which a wrong type on our undefined symbol hides
# from GNU ld: the program then crashes before main.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/static-link.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/static_link.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64; do
    compiler=(cc)
    runner=()
    if [[ $arch != x86_64 ]]; then
        if [[ ${1:-} != --cross ]]; then continue; fi
        compiler=("$arch-linux-gnu-gcc")
        runner=("qemu-$arch")
    fi
    "$work/emit" "$arch" >"$work/$arch.o"
    # Compilers and assemblers give an undefined symbol no type.
    readelf -sW "$work/$arch.o" | awk '$7 == "UND" && $8 == "memcpy" {found = $4} END {print "memcpy is " found; exit found != "NOTYPE"}'
    "${compiler[@]}" -static -O2 -Wall -Wextra -Werror tests/static_link.c "$work/$arch.o" -o "$work/run"
    "${runner[@]}" "$work/run"
    echo "$arch static link passed"
done
