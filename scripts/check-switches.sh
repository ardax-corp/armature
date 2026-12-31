#!/usr/bin/env bash
# Build all object formats and run the Linux fixtures against a C oracle.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/switches.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/switch_fixture.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    "$work/emit" "$arch" >"$work/switch.o"
    if [[ $arch == *-* && -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
        mkdir -p "$ARMATURE_GRAPH_FIXTURES"
        cp "$work/switch.o" "$ARMATURE_GRAPH_FIXTURES/$arch-switch.o"
    fi
    if [[ $arch == x86_64 || ( ${1:-} == --cross && $arch != *-* ) ]]; then
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/test" tests/switch_run.c "$work/switch.o"
        echo "$arch integer switches passed"
    else
        echo "$arch integer switches emitted"
    fi
done
