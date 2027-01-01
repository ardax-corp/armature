#!/usr/bin/env bash
# Check normal returns and C++ unwinding across packed SIMD calls.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/packed-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/packed_cleanup.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch == aarch64 ]]; then
        compiler=(aarch64-linux-gnu-g++ -static)
        run=(qemu-aarch64)
    fi
    "$work/emit" "$arch" >"$work/packed.o"
    readelf --debug-dump=decodedline "$work/packed.o" >"$work/lines"
    pc=$(awk '$1 == "packed.coil" && $2 == 42 {print $3}' "$work/lines")
    [[ -n $pc ]]
    if command -v llvm-objdump >/dev/null; then
        llvm-objdump -d --no-show-raw-insn "$work/packed.o" >"$work/asm"
        grep -Eq "^[[:space:]]*$(printf '%x' "$pc"):[[:space:]]+(callq?[[:space:]]+[*]|blr[[:space:]])" "$work/asm"
    fi
    "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
        -fomit-frame-pointer -Wl,-z,text tests/packed_cleanup.cpp "$work/packed.o" -o "$work/run"
    "${run[@]}" "$work/run"
    echo "$arch packed cleanup passed (direct and indirect)"
done
