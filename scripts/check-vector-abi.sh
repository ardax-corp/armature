#!/usr/bin/env bash
# Use the same C declarations as the native Windows and Darwin checks.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/vector-abi.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/platform_vectors.coil -o "$work/emit"
printf '#define VECTOR_MAIN\n#include "platform_vectors.h"\n' >"$work/main.c"
for target in x86_64 aarch64 riscv64 riscv64+v; do
    "$work/emit" "$target" >"$work/vectors.o"
    readelf -Ws "$work/vectors.o" >"$work/symbols"
    if grep -Eq ' bridge_(pair|many|offsets)$' "$work/symbols"; then
        echo "Unexpected vector adapter on $target" >&2
        exit 1
    fi
    readelf -rW "$work/vectors.o" >"$work/relocs"
    case "$target" in
        x86_64) call=R_X86_64_PLT32 ;;
        aarch64) call=R_AARCH64_CALL26 ;;
        riscv64*) call='R_RISCV_CALL(_PLT)?' ;;
    esac
    grep -Eq "$call .* value_offsets " "$work/relocs"
    if [[ $target == riscv64+v ]]; then
        export QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0
    fi
    scripts/run-linux-fixture.sh "${target%+v}" "$work/test" -Itests "$work/main.c" "$work/vectors.o"
    flags=(-O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer)
    if [[ $target == x86_64 ]]; then
        cc "${flags[@]}" tests/vector_unwind.c "$work/vectors.o" -o "$work/walk"
        "$work/walk"
    elif [[ ${1:-} == --cross ]]; then
        arch=${target%+v}
        if [[ $arch == riscv64 ]]; then
            # GCC 15 with V enabled can pass fixed stack vectors by
            # reference. Both Armature profiles use baseline LP64D.
            flags+=(-march=rv64gc -mabi=lp64d)
        fi
        "$arch-linux-gnu-gcc" "${flags[@]}" -static tests/vector_unwind.c "$work/vectors.o" -o "$work/walk"
        if [[ $target == riscv64+v ]]; then
            # The statically linked Ubuntu runtime can require RVA23.
            # Keep the freestanding test above on the minimal V profile.
            QEMU_CPU=max,vlen=128 qemu-riscv64 "$work/walk"
        else
            "qemu-$arch" "$work/walk"
        fi
    fi
    echo "$target fixed C vector and scalar calls passed"
done
# Ordinary signatures: vectors beside scalars and records, through direct and
# indirect calls, callbacks, entry loops and a stack walk.
"${COIL:-coil}" package --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/vector_signature.coil -o "$work/signatures"
check_signatures() {
    local target=$1 mode=$2 seed=7
    local out="$work/$target-$mode" run=() cc=cc
    local flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer)
    case "$target" in
        aarch64) cc=aarch64-linux-gnu-gcc run=(qemu-aarch64) flags+=(-static) ;;
        riscv64*)
            cc=riscv64-linux-gnu-gcc run=(qemu-riscv64 -cpu max)
            flags+=(-static -march=rv64gc -mabi=lp64d) ;;
    esac
    if [[ $mode == plain ]]; then flags+=(-DPLAIN); fi
    mkdir "$out"
    "$work/signatures" c "$mode" "$seed" >"$out/vector_signature.h"
    "$work/signatures" "$target" "$mode" "$seed" >"$out/signatures.o"
    "$cc" "${flags[@]}" "-I$out" tests/vector_signature.c "$out/signatures.o" -o "$out/run"
    printf '%s %s: ' "$target" "$mode"
    "${run[@]}" "$out/run"
}
unset QEMU_CPU
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64 riscv64+v); fi
for target in "${targets[@]}"; do
    check_signatures "$target" frames
    check_signatures "$target" plain
done
