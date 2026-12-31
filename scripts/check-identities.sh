#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/identities.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/identities.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    "$work/emit" "$arch" >"$work/$arch.o"
    case "$arch" in
        x86_64|aarch64|riscv64|riscv64+v)
            # Compare actual text bytes, excluding alignment and object metadata.
            readelf -Ws "$work/$arch.o" | awk -v target="$arch" '
                $4 == "FUNC" && $8 ~ /^original_/ { before += $3 }
                $4 == "FUNC" && $8 ~ /^compact_/ { after += $3 }
                END {
                    if (!after || after >= before) exit 1
                    print target, "identity functions:", before, "->", after, "bytes"
                }'
            if [[ ${arch%+v} == "$(uname -m)" || ${1:-} == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/identities.c "$work/$arch.o"
                echo "$arch identity execution passed"
            fi ;;
    esac
done
