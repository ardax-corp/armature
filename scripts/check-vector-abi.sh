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
"$work/signatures" c >"$work/vector_signature.h"
for target in x86_64 aarch64 riscv64 riscv64+v; do
    arch=${target%+v}
    if [[ $target != x86_64 && ${1:-} != --cross ]]; then continue; fi
    "$work/signatures" "$target" >"$work/signatures.o"
    flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer)
    run=()
    case "$target" in
        x86_64) cc=cc ;;
        aarch64) cc=aarch64-linux-gnu-gcc run=(qemu-aarch64) ;;
        riscv64*)
            cc=riscv64-linux-gnu-gcc run=(qemu-riscv64 -cpu max)
            flags+=(-march=rv64gc -mabi=lp64d) ;;
    esac
    if [[ $target != x86_64 ]]; then flags+=(-static); fi
    "$cc" "${flags[@]}" "-I$work" tests/vector_signature.c "$work/signatures.o" -o "$work/signature-run"
    echo "$target $("${run[@]}" "$work/signature-run")"
done
