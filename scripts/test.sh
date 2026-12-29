#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
coil fmt --check src tests examples benchmarks adapters
scripts/check-docs.sh
coil test --root adapters --root src --root "$stdlib" tests
mkdir -p target
for arch in x86_64 aarch64; do
    coil --fold-calls off --root src --root "$stdlib" examples/emit.coil -- "$arch" > "target/$arch.o"
    coil --fold-calls off --root src --root "$stdlib" examples/emit.coil -- "$arch" flow > "target/$arch-flow.o"
    coil --fold-calls off --root src --root "$stdlib" examples/typed.coil -- "$arch" > "target/$arch-typed.o"
    coil --fold-calls off --root src --root "$stdlib" examples/blocks.coil -- "$arch" > "target/$arch-blocks.o"
    coil --fold-calls off --root src --root "$stdlib" examples/memory.coil -- "$arch" > "target/$arch-memory.o"
    for case in reduction loop; do
        coil --fold-calls off --root src --root "$stdlib" examples/pressure.coil -- "$arch" "$case" > "target/$arch-$case.o"
    done
    readelf -Ws "target/$arch.o" | grep 'FUNC .*GLOBAL .* example$'
done
host=$(uname -m)
cc -std=c11 -O2 -Wall -Wextra -Werror tests/native.c \
    "target/$host"{,-flow,-typed,-blocks,-reduction,-loop,-memory}.o -o target/native
target/native
scripts/check-adapter.sh
if [[ ${1:-} == --cross ]]; then
    python3 tests/cross.py target
fi
