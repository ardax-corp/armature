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
coil compile --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off --auto-par off testing/self_block.coil -o "$work/block.ccoil"
emit=armature::Code::offset,armature::Code::emit,armature::Code::arm_constant,armature::Code::x86_constant,armature::Code::patch_x86,armature::Code::patch_arm,armature::Code::x86_rr,armature::Code::finish
widths=armature::ir::single_result,armature::ir::buffer_result,armature::ir::mixed64,armature::ir::two_fields,armature::ir::record_width,armature::ir::floating,armature::ir::signature_only,armature::ir::width_bytes
for arch in "${targets[@]}"; do
    for fixture in emit builder block call result operands scan division literal value flow; do
        archive=$work/driver.ccoil
        case "$fixture" in
            emit) names=$emit ;;
            builder) names=armature::ssa::Builder::push ;;
            block) names=insert; archive=$work/block.ccoil ;;
            call) names=armature::ir::call_result ;;
            result) names=armature::ir::result_value,$widths ;;
            operands) names=armature::ir::operands,armature::ir::vector_operands ;;
            scan) names=armature::ir::has_float ;;
            division) names=armature::wide_div::needs_loop ;;
            literal) names=armature::simplify::literal ;;
            value) names=armature::simplify::value ;;
            flow) names=armature::simplify::Flow::send ;;
        esac
        for mode in normal optimized; do
            flags=()
            if [[ $fixture == flow ]]; then flags+=(--defer queue_cleanup --mixed-pairs private_); fi
            if [[ $fixture == scan || $fixture == division || $fixture == literal || $fixture == value ]]; then flags+=(--defer queue_cleanup); fi
            if [[ $mode == optimized ]]; then flags+=(--optimize); fi
            scripts/archive-object.sh "$archive" --closure "$names" "$arch" \
                "$work/code.o" --coil-unwind panic --debug-lines --unwind-tables "${flags[@]}" \
                2>"$work/$mode" || { cat "$work/$mode" >&2; exit 1; }
            scripts/run-linux-fixture.sh "$arch" "$work/test" "tests/self_$fixture.c" "$work/code.o"
        done
        cmp "$work/normal" "$work/optimized"
    done
    echo "$arch passed Armature byte, word and constant emission, branch patching, register encoding, retained buffers, block and SSA insertion, call result selection, width normalization, operand queries, retained element scans, wide division detection, literal folding, integer comparisons, flow propagation and helper failures"
done
