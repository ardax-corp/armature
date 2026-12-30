#!/usr/bin/env bash
# Compile the actual Coil driver and re-emit its byte buffer methods.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
work=$(mktemp -d target/self-emit.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64)
fi
coil compile --root src --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off --auto-par off --allow-read adapters/native.coil -o "$work/driver.ccoil"
emit=armature::Code::offset,armature::Code::emit,armature::Code::arm_constant,armature::Code::x86_constant,armature::Code::patch_x86,armature::Code::patch_arm,armature::Code::x86_rr,armature::Code::finish
for arch in "${targets[@]}"; do
    for fixture in emit builder; do
        names=$emit
        if [[ $fixture == builder ]]; then names=armature::ssa::Builder::push; fi
        for mode in normal optimized; do
            flags=()
            if [[ $mode == optimized ]]; then flags+=(--optimize); fi
            scripts/archive-object.sh "$work/driver.ccoil" --closure "$names" "$arch" \
                "$work/code.o" --coil-unwind panic --debug-lines --unwind-tables "${flags[@]}" \
                2>"$work/$mode" || { cat "$work/$mode" >&2; exit 1; }
            scripts/run-linux-fixture.sh "$arch" "$work/test" "tests/self_$fixture.c" "$work/code.o"
        done
        cmp "$work/normal" "$work/optimized"
    done
    echo "$arch passed Armature byte, word and constant emission, branch patching, register encoding, retained buffers, SSA insertion and helper failures"
done
