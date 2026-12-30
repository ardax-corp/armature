#!/usr/bin/env bash
# Compare materialized and scalarized mixed fields on both rounding contracts.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
"${COIL:-coil}" package --release --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/precision.coil -o target/emit-precision
for arch in x86_64 aarch64 riscv64 x86_64-macos aarch64-macos x86_64-windows; do
    obj="target/$arch-precision.o"
    target/emit-precision "$arch" >"$obj"
    case "$arch" in
        *-macos|*-windows) continue ;;
    esac
    echo "$arch function sizes in bytes"
    readelf -Ws "$obj" | awk '$4 == "FUNC" && $7 != "UND" {print $8, $3}'
    if [[ $arch == "$(uname -m)" ]]; then
        cc -std=c11 -O2 -Wall -Wextra -Werror tests/precision.c "$obj" -o target/precision
        target/precision
    elif [[ ${1:-} == --cross ]]; then
        scripts/run-linux-fixture.sh "$arch" "target/$arch-precision" tests/precision.c "$obj"
    fi
done
