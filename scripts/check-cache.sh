#!/usr/bin/env bash
# Compare independent compiler invocations with and without a disk cache.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/cache.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --allow-read --allow-write \
    --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" examples/cached.coil -o "$work/build"
arch=${1:-x86_64}
count=${2:-128}
run_build() {
    local label=$1 directory=$2 revision=$3 expected_hits=$4 expected_misses=$5
    local hits misses failures ns
    read -r hits misses failures ns < <("$work/build" "$arch" "$directory" "$count" "$revision" "$work/$label.o")
    [[ $hits == "$expected_hits" && $misses == "$expected_misses" && $failures == 0 ]]
    printf '%s hits=%s misses=%s elapsed_us=%s\n' "$label" "$hits" "$misses" "$((ns / 1000))"
}
run_build direct - 1 0 0
run_build cold "$work/store" 1 0 "$count"
run_build warm "$work/store" 1 "$count" 0
cmp "$work/direct.o" "$work/cold.o"
cmp "$work/direct.o" "$work/warm.o"
run_build edit "$work/store" 2 "$((count - 1))" 1
run_build rebuilt - 2 0 0
cmp "$work/edit.o" "$work/rebuilt.o"
if cmp -s "$work/direct.o" "$work/edit.o"; then
    echo "edit did not change the emitted object" >&2
    exit 1
fi
