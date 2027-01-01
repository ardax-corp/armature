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
    if [[ $arch != riscv64+v ]]; then
        debug="$work/$arch-debug.o"
        "$work/emit" "$arch" --debug-sum >"$debug"
        scripts/run-linux-fixture.sh "$arch" "$work/debug" tests/debug_reduction.c "$debug"
        readelf --debug-dump=decodedline "$debug" >"$work/lines"
        awk '$1 ~ /debug_reduction.c$/ && $2 == 8 {updates++}
             END {exit updates < 2}' "$work/lines"
        if [[ $arch == x86_64 ]]; then
            # Both the packed adds and the scalar remainder belong to sum += value.
            objdump -dl --no-show-raw-insn "$debug" >"$work/source"
            awk '/debug_reduction[.]c:/ {
                     split($0, parts, ":")
                     line = parts[2] + 0
                     if (line == 7) tail = 1
                 }
                 /[[:space:]]paddd[[:space:]]/ {if (line != 8) exit 1; packed++}
                 tail && /[[:space:]]add[[:space:]]+%[er][^,]*,%e/ {if (line != 8) exit 1; scalar++}
                 END {if (!packed || !scalar) exit 1}' "$work/source"
        fi
    fi
    echo "$arch vector reductions passed"
done
