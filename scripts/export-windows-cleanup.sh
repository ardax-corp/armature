#!/usr/bin/env bash
# Write the Windows objects and the JIT image whose owners are released when
# an exception passes. scripts/run-windows-cleanup.sh throws through them.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
fixtures=${ARMATURE_GRAPH_FIXTURES:-target/graph-fixtures}
mkdir -p "$fixtures"
work=$(mktemp -d target/windows-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
roots=(--fold-calls off --root testing --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}")
groups=(graph buffer pair packed vector)
builds=()
for name in "${groups[@]}"; do
    "${COIL:-coil}" package "${roots[@]}" "examples/${name}_cleanup.coil" -o "$work/$name" &
    builds+=($!)
done
"${COIL:-coil}" package "${roots[@]}" testing/windows_cleanup_image.coil -o "$work/image" &
builds+=($!)
for build in "${builds[@]}"; do wait "$build"; done

prefix=$fixtures/x86_64-windows-cleanup
objects=()
for name in "${groups[@]}"; do
    "$work/$name" x86_64-windows >"$prefix-$name.o"
    objects+=("$prefix-$name.o")
done
python3 -B tests/coff_cleanup.py "${objects[@]}"
"$work/image" >"$prefix-image.o"
