#!/usr/bin/env bash
# Link vectorized graphs to a scalar C oracle. The host also checks overreads.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/reductions.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src --root testing \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/emit_reductions.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    obj="$work/$arch-reduction.o"
    "$work/emit" "$arch" >"$obj"
    if [[ $arch == *-* ]]; then
        if [[ -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_GRAPH_FIXTURES"
            cp "$obj" "$ARMATURE_GRAPH_FIXTURES/"
        fi
        continue
    fi
    flags=()
    if [[ $arch == x86_64 ]]; then
        flags+=(-DGUARD_PAGE)
        objdump -d "$obj" >"$work/disasm"
        for op in paddd paddq pxor pand por pmuludq; do grep -qw "$op" "$work/disasm"; done
    elif [[ ${1:-} != --cross ]]; then
        continue
    elif [[ $arch == riscv64+v ]]; then
        export QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0
    fi
    scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "${flags[@]}" tests/vector_reductions.c "$obj"
    echo "$arch vector reductions passed"
done
