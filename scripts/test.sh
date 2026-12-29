#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
coil fmt --check src tests/backend.coil examples benchmarks
coil test --root src --root "$stdlib" tests/backend.coil
mkdir -p target
for arch in x86_64 aarch64; do
    coil --fold-calls off --root src --root "$stdlib" examples/emit.coil -- "$arch" > "target/$arch.o"
    readelf -Ws "target/$arch.o" | grep 'FUNC .*GLOBAL .* example$'
done
cc -std=c11 -O2 -Wall -Wextra -Werror tests/native.c "target/$(uname -m).o" -o target/native
target/native
if [[ ${1:-} == --cross ]]; then
    python3 tests/cross.py target
fi
