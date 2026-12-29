#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
fixture=adapters/fixtures/integer.coil
mkdir -p target
for engine in native wasm; do
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$fixture" > "target/coil-$engine.txt"
done
for arch in x86_64 aarch64 riscv64; do
    for name in choose series unpack split_words; do
        scripts/coil-object.sh "$fixture" "$name" "$arch" "target/$arch-$name.o"
    done
done
cc -std=c11 -O2 -Wall -Wextra -Werror tests/adapter.c "target/$(uname -m)"-{choose,series,unpack,split_words}.o -o target/adapter
target/adapter > target/armature.txt
diff -u target/coil-native.txt target/armature.txt
diff -u target/coil-wasm.txt target/armature.txt
echo "Coil native, Coil wasm and Armature agree on $(wc -l < target/armature.txt) results"
