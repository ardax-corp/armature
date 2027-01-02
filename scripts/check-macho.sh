#!/usr/bin/env bash
# Link Darwin objects with LLD and run their code without a Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
linker=${LD64_LLD:-ld64.lld}
if ! command -v "$linker" >/dev/null && [[ -z ${LD64_LLD:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/ld64.lld"
fi
roots=(--fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}")
builds=()
for name in graph buffer pair; do
    coil package "${roots[@]}" "examples/${name}_cleanup.coil" -o "target/emit-macho-$name" &
    builds+=($!)
done
for build in "${builds[@]}"; do wait "$build"; done
for arch in x86_64 arm64; do
    prefix="target/macho-$arch"
    flags=(-target "$arch-apple-macos11" -ffreestanding -fno-stack-protector -O2)
    coil "${roots[@]}" examples/macho.coil -- "$arch" >"$prefix.o"
    target=x86_64-macos
    if [[ $arch == arm64 ]]; then target=aarch64-macos; fi
    coil "${roots[@]}" testing/platform_vectors.coil -- "$target" >"$prefix-vectors.o"
    imports=()
    if [[ ${1:-} == --adapter ]]; then
        bash scripts/platform-imports.sh "$target" "$prefix"
        flags+=(-DCHECK_IMPORTS)
        imports=("$prefix-group.o" "$prefix-series.o" "$prefix-memory.o"
                 "$prefix-atomics.o" "$prefix-atomic-calls.o" "$prefix-pairs.o")
    fi
    clang "${flags[@]}" -c tests/macho.c -o "$prefix-c.o"
    extra=()
    if [[ $arch == arm64 ]]; then
        coil "${roots[@]}" testing/darwin.coil >target/darwin-abi.o
        clang "${flags[@]}" -c tests/darwin.c -o target/darwin-arm64-c.o
        extra=(target/darwin-abi.o target/darwin-arm64-c.o)
    fi
    "$linker" -arch "$arch" -platform_version macos 11.0 11.0 -e _run_macho \
        -o "$prefix-linked" "$prefix-c.o" "$prefix.o" "$prefix-vectors.o" "${extra[@]}" "${imports[@]}"
    python3 tests/macho.py "$prefix.o" "$prefix-linked" "$arch"
    # scripts/run-macos-cleanup.sh throws through these objects on a Mac.
    for name in graph buffer pair; do
        "target/emit-macho-$name" "$target" >"$prefix-$name-cleanup.o"
        python3 tests/macho_cleanup.py "$prefix-$name-cleanup.o"
        "$linker" -arch "$arch" -platform_version macos 11.0 11.0 -dylib -undefined dynamic_lookup \
            -o "$prefix-$name-cleanup.dylib" "$prefix-$name-cleanup.o"
    done
done
