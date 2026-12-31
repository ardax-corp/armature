#!/usr/bin/env bash
# Call the platform snprintf from generated code, directly and by pointer.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/variadic.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/variadic.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" >"$obj"
    flags=(-std=c11 -O2 -Wall -Wextra -Werror tests/variadic.c "$obj" -o "$work/run")
    case $arch in
        x86_64)
            cc "${flags[@]}"
            "$work/run" ;;
        aarch64|riscv64)
            if [[ ${1:-} != --cross ]]; then continue; fi
            "$arch-linux-gnu-gcc" -static "${flags[@]}"
            "qemu-$arch" "$work/run" ;;
        *)
            if [[ $arch == *-* && -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_GRAPH_FIXTURES"
                cp "$obj" "$ARMATURE_GRAPH_FIXTURES/$arch-variadic.o"
            fi
            continue ;;
    esac
    echo "$arch variadic formatting passed"
done
