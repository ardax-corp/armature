#!/usr/bin/env bash
# Check normal returns and C++ unwinding across ordinary calls with vectors.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/vector-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/vector_cleanup.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    case $arch in
        aarch64)
            # Pointer authentication is slow to emulate and not needed here.
            compiler=(aarch64-linux-gnu-g++ -static)
            run=(qemu-aarch64 -cpu cortex-a57)
            ;;
        riscv64)
            # With V enabled GCC can pass fixed vectors by reference.
            compiler=(riscv64-linux-gnu-g++ -static -march=rv64gc -mabi=lp64d)
            run=(qemu-riscv64 -cpu max)
            ;;
    esac
    "$work/emit" "$arch" >"$work/vector.o"
    readelf --debug-dump=decodedline "$work/vector.o" >"$work/lines"
    grep -Eq '^vector.coil +42 ' "$work/lines"
    grep -Eq '^vector.coil +43 ' "$work/lines"
    "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
        -fomit-frame-pointer -Wno-psabi -Wl,-z,text tests/vector_cleanup.cpp "$work/vector.o" -o "$work/run"
    "${run[@]}" "$work/run"
    echo "$arch vector cleanup passed (direct and indirect)"
done
