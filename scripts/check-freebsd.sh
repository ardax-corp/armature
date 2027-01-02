#!/usr/bin/env bash
# Use the same data and JIT fixtures as the other ELF targets.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
linker=${LLD:-ld.lld}
if ! command -v "$linker" >/dev/null && [[ -z ${LLD:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/ld.lld"
fi
mkdir -p target/freebsd
roots=(--fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}")
coil package "${roots[@]}" examples/data.coil -o target/freebsd/data
coil package "${roots[@]}" examples/graph_cleanup.coil -o target/freebsd/graph
coil package "${roots[@]}" --root examples testing/jit_cleanup_image.coil -o target/freebsd/emit
for arch in x86_64 aarch64; do
    dest=target/freebsd/$arch
    mkdir -p "$dest"
    spec=$arch-freebsd
    target/freebsd/data "$spec" >"$dest/data.o"
    target/freebsd/graph "$spec" >"$dest/graph.o"
    clang --target="$arch-unknown-freebsd14.4" -O2 -ffreestanding -fPIC -fno-stack-protector \
        -c tests/data.c -o "$dest/caller.o"
    "$linker" -shared -z defs -z text -z max-page-size=16384 "$dest/data.o" "$dest/caller.o" -o "$dest/data.so"
    python3 tests/elf_shared.py "$dest/data.so" "$spec"
    target/freebsd/emit "$spec" >"$dest/cleanup.image"
    layout=$(target/freebsd/emit "$spec" --layout)
    printf 'static constexpr Layout layouts[] = {{%s}};\n' "${layout// /,}" >"$dest/cleanup_layout.h"
done
