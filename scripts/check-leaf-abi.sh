#!/usr/bin/env bash
# After build-library.sh. Link plain machine-code bytes with an independent C caller.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/leaf-abi.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
targets=(x86_64)
case ${1:-} in
    "") ;;
    --cross) targets+=(aarch64 riscv64 riscv64+v) ;;
    *) echo "usage: $0 [--cross]" >&2; exit 2 ;;
esac
export PATH="$PWD/.tools:$PATH"
export LIBRARY_PATH="$PWD/target${LIBRARY_PATH:+:$LIBRARY_PATH}"
export LD_LIBRARY_PATH="$PWD/target${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iadapters tests/typed_text.c \
    -Ltarget -larmature -o "$work/text"
"$work/text"
scripts/prepare-archive.sh
cargo build --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build \
    --features leaves --example leaf-abi
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --auto-par off --fold-calls off adapters/fixtures/leaf_abi.coil -o "$work/input.ccoil"
for arch in "${targets[@]}"; do
    runner=()
    if [[ $arch == riscv64+v ]]; then
        runner=(env QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0)
    fi
    for mode in plain optimized; do
        dir="$work/$arch-$mode"
        target/archive-build/debug/examples/leaf-abi "$arch" "$dir" "$work/input.ccoil" "$mode" >"$work/code.S"
        if [[ ${ARMATURE_CHECK_STACK:-0} == 1 ]]; then
            python3 testing/group_stack.py "${arch%+v}" "$dir"
        fi
        "${runner[@]}" scripts/run-linux-fixture.sh "${arch%+v}" "$dir/run" "-DEXPECTED_SITE=$(cat "$dir/site.txt")" \
            tests/leaf_abi.c "$work/code.S"
    done
    echo "$arch raw leaf ABI and direct-call group passed (plain and optimized)"
done
