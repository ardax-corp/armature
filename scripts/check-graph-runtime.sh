#!/usr/bin/env bash
# Emit one graph fixture per profile and compare against the destination C ABI.
set -euo pipefail
cd "$(dirname "$0")/.."
group=$1
shift
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/$group.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root testing --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    "testing/$group.coil" -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" >"$obj"
    if [[ $group == tail_calls && $arch == aarch64 ]]; then
        # An ordinary call and a tail call of external functions.
        readelf -Wr "$obj" >"$work/relocations"
        grep -Eq 'R_AARCH64_CALL26 .* clobber ' "$work/relocations"
        grep -Eq 'R_AARCH64_JUMP26 .* clobber ' "$work/relocations"
        if grep -E 'R_AARCH64_CALL26 .* (even|odd) ' "$work/relocations"; then exit 1; fi
    fi
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer "tests/$group.c" "$obj" -o "$work/run")
    case $arch in
        x86_64)
            cc "${flags[@]}"
            "$work/run" ;;
        aarch64|riscv64)
            if [[ ${1:-} != --cross ]]; then continue; fi
            "$arch-linux-gnu-gcc" -static "${flags[@]}"
            "qemu-$arch" "$work/run" ;;
        riscv64+v)
            if [[ ${1:-} != --cross || $group != vector_* ]]; then continue; fi
            riscv64-linux-gnu-gcc -static "${flags[@]}"
            # The statically linked guest libc can require RVA23, including Zcb and Zicond.
            for bits in 128 256 512; do
                qemu-riscv64 -cpu "max,vlen=$bits" "$work/run"
            done ;;
        *)
            if [[ $arch == *-* && -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_GRAPH_FIXTURES"
                cp "$obj" "$ARMATURE_GRAPH_FIXTURES/$arch-$group.o"
            fi
            continue ;;
    esac
    echo "$arch $group passed"
done
