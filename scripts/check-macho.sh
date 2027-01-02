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
# Compile each driver once for every Darwin destination.
coil package "${roots[@]}" examples/macho.coil -o target/emit-macho
coil package "${roots[@]}" testing/platform_vectors.coil -o target/emit-macho-vectors
coil package "${roots[@]}" testing/darwin.coil -o target/emit-darwin-abi
profiles=(x86_64 arm64)
if [[ ${1:-} != --adapter ]]; then
    profiles+=(aarch64-apple-ios aarch64-apple-ios-sim)
fi
for profile in "${profiles[@]}"; do
    arch=arm64
    platform=macos
    minimum=11.0
    triple="$profile-apple-macos11"
    target=$profile
    case $profile in
        x86_64) arch=x86_64; target=x86_64-macos ;;
        arm64) target=aarch64-macos ;;
        aarch64-apple-ios) platform=ios; minimum=14.0; triple=arm64-apple-ios14.0 ;;
        aarch64-apple-ios-sim) platform=ios-simulator; minimum=14.0; triple=arm64-apple-ios14.0-simulator ;;
    esac
    prefix="target/macho-$profile"
    flags=(-target "$triple" -ffreestanding -fno-stack-protector -O2)
    target/emit-macho "$profile" >"$prefix.o"
    target/emit-macho-vectors "$target" >"$prefix-vectors.o"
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
        target/emit-darwin-abi "$target" >"$prefix-abi.o"
        clang "${flags[@]}" -c tests/darwin.c -o "$prefix-abi-c.o"
        extra=("$prefix-abi.o" "$prefix-abi-c.o")
    fi
    link_flags=()
    objects=("$prefix.o" "$prefix-vectors.o")
    if [[ $platform != macos ]]; then
        # Unicorn maps segments at their linked addresses without running dyld.
        # Leave static pointers usable without decoding chained rebases.
        link_flags=(-no_fixup_chains)
        llvm-ar rcs --format=darwin "$prefix.a" "${objects[@]}" "$prefix-abi.o"
        objects=("$prefix.a")
        extra=("$prefix-abi-c.o")
    fi
    "$linker" "${link_flags[@]}" -arch "$arch" -platform_version "$platform" "$minimum" "$minimum" -e _run_macho \
        -o "$prefix-linked" "$prefix-c.o" "${objects[@]}" "${extra[@]}" "${imports[@]}"
    python3 tests/macho.py "$prefix.o" "$prefix-linked" "$arch" "$platform"
    if [[ $platform != macos ]]; then continue; fi
    # scripts/run-macos-cleanup.sh throws through these objects on a Mac.
    for name in graph buffer pair; do
        "target/emit-macho-$name" "$target" >"$prefix-$name-cleanup.o"
        python3 tests/macho_cleanup.py "$prefix-$name-cleanup.o"
        "$linker" -arch "$arch" -platform_version macos 11.0 11.0 -dylib -undefined dynamic_lookup \
            -o "$prefix-$name-cleanup.dylib" "$prefix-$name-cleanup.o"
    done
done
