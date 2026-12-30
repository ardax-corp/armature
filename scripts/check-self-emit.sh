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
    cat > "$work/aarch64.S" <<'ASM'
.globl _start
_start:
    bl main
    mov x8, #93
    svc #0
ASM
    cat > "$work/riscv64.S" <<'ASM'
.globl _start
_start:
    call main
    li a7, 93
    ecall
ASM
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
            args=(-O2 -Wall -Wextra -Werror "tests/self_$fixture.c" "$work/code.o" -o "$work/test")
            if [[ $arch == x86_64 ]]; then
                cc "${args[@]}"
                "$work/test"
            else
                if [[ $arch == riscv64 ]]; then args+=(-march=rv64imfd -mabi=lp64d); fi
                clang --target="$arch-linux-gnu" -fuse-ld=lld -ffreestanding -fno-stack-protector \
                    -nostdlib -static -Wl,-e,_start "$work/$arch.S" "${args[@]}"
                "qemu-$arch" "$work/test"
            fi
        done
        cmp "$work/normal" "$work/optimized"
    done
    echo "$arch passed Armature byte, word and constant emission, branch patching, register encoding, retained buffers, SSA insertion and helper failures"
done
