#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/narrow-fields.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/narrow_fields.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    "$work/emit" "$arch" >"$work/$arch.o"
    case "$arch" in
        x86_64|aarch64|riscv64)
            if [[ $arch == "$(uname -m)" || ${1:-} == --cross ]]; then
                scripts/run-linux-fixture.sh "$arch" "$work/run" tests/narrow_fields.c "$work/$arch.o"
                echo "$arch narrow record equivalence passed"
            fi ;;
    esac
done
