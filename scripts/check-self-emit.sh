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
"${COIL:-coil}" compile --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off --auto-par off --allow-read adapters/native.coil -o "$work/driver.ccoil"
"${COIL:-coil}" compile --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off --auto-par off testing/self_block.coil -o "$work/block.ccoil"
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o "$work/buffers.ccoil"
target/archive-build/debug/armature-select "$work/block.ccoil" --closure \
    finish_buffer "$work/finish.cnmir" >/dev/null
python3 -B testing/share_return.py "$work/finish.cnmir"
target/archive-build/debug/armature-select "$work/buffers.ccoil" --closure \
    batch,choose_batch,select_batch,last_batch "$work/buffers.cnmir" >/dev/null
python3 -B testing/buffers.py "$work/buffers.cnmir"
target/archive-build/debug/armature-select "$work/buffers.ccoil" --closure \
    fill_buffers,pack_buffers,encode_words,index_buffers,alternate,repeat_buffer "$work/columns.cnmir" >/dev/null
target/archive-build/debug/armature-select "$work/buffers.ccoil" --closure \
    'index_buffers$own,alternate$own,repeat_buffer$own' "$work/owned.cnmir" >/dev/null
python3 -B testing/columns.py "$work/columns.cnmir" "$work/owned.cnmir"
target/archive-build/debug/armature-select "$work/buffers.ccoil" --closure \
    build_buffers "$work/move.cnmir" >/dev/null
python3 -B testing/move.py "$work/move.cnmir" "${targets[@]}"
target/archive-build/debug/armature-select "$work/buffers.ccoil" --closure \
    build_rows "$work/rows.cnmir" >/dev/null
python3 -B testing/rows.py "$work/rows.cnmir"
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    'coil::words::prepend$inst$armature::ir::Node' "$work/prepend.cnmir" >/dev/null
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    'coil::words::prepend$inst$armature::ir::Node$own' "$work/prepend-own.cnmir" >/dev/null
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    'coil::words::prepend$inst$int' "$work/extend.cnmir" >/dev/null
python3 -B testing/extend.py "$work/extend.cnmir"
python3 -B testing/prepend.py "$work/prepend.cnmir" "$work/prepend-own.cnmir"
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    string::formatting::begin "$work/reserve.cnmir" >/dev/null
python3 -B testing/reserve.py "$work/reserve.cnmir"
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    armature::flow::filled,armature::cse::scratch "$work/fill.cnmir" >/dev/null
python3 -B testing/scalar_builder.py "$work/fill.cnmir"
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    armature::graph::Block::new "$work/new.cnmir" >/dev/null
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    'armature::graph::Block::new$own' "$work/new-own.cnmir" >/dev/null
python3 -B testing/shared_object.py "$work/new.cnmir" "$work/new-own.cnmir"
target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    armature::wide_div::needs_loop "$work/handoff.cnmir" >/dev/null
python3 -B testing/payload_handoff.py "$work/handoff.cnmir"
scripts/check-self-kernels.sh "$work" "${targets[@]}"
emit=armature::Code::offset,armature::Code::emit,armature::Code::arm_constant,armature::Code::x86_constant,armature::Code::patch_x86,armature::Code::patch_arm,armature::Code::x86_rr
widths=test_single_result,test_buffer_result,test_mixed64,test_two_fields,test_record_width,test_floating,test_signature_only,test_width_bytes
for arch in "${targets[@]}"; do
    for fixture in emit builder block new call result operands scan division literal value flow reserve fill buffers columns encode references move rows prepend extend shifted; do
        archive=$work/driver.ccoil
        case "$fixture" in
            emit) names=$emit ;;
            builder) names=armature::ssa::Builder::push ;;
            buffers) names=batch,choose_batch,select_batch,last_batch; archive=$work/buffers.ccoil ;;
            columns) names=fill_buffers,pack_buffers; archive=$work/buffers.ccoil ;;
            references) names='index_buffers,alternate,repeat_buffer,index_buffers$own,alternate$own,repeat_buffer$own'; archive=$work/buffers.ccoil ;;
            move) names=build_buffers; archive=$work/buffers.ccoil ;;
            rows) names='build_rows,build_rows$own'; archive=$work/buffers.ccoil ;;
            shifted) names=shifted,shifted_bytes,shifted_singles,shifted_doubles; archive=$work/buffers.ccoil ;;
            extend) names='coil::words::prepend$inst$int' ;;
            prepend) names='coil::words::prepend$inst$armature::ir::Node,coil::words::prepend$inst$armature::ir::Width,coil::words::prepend$inst$armature::ir::Node$own,coil::words::prepend$inst$armature::ir::Width$own' ;;
            encode) names=encode_words,shifted_flags; archive=$work/buffers.ccoil ;;
            new) names='armature::graph::Block::new,armature::graph::Block::new$own' ;;
            block) names=insert; archive=$work/block.ccoil ;;
            call) names=armature::ir::call_result ;;
            result) names=armature::ir::result_value,$widths; archive=$work/block.ccoil ;;
            operands) names=armature::ir::operands,armature::ir::vector_operands ;;
            scan) names=armature::ir::has_float ;;
            division) names=armature::wide_div::needs_loop ;;
            literal) names=armature::simplify::literal ;;
            value) names=armature::simplify::value ;;
            reserve) names='Vec::with_capacity$scalar,Vec::with_capacity$ptr,Vec::with_capacity$bytes,Vec::new$scalar,Vec::new$ptr,Vec::new$bytes,string::formatting::begin' ;;
            flow) names=armature::simplify::Flow::send ;;
            fill) names=armature::flow::filled,armature::passes::remap_args,armature::cse::scratch ;;
        esac
        for mode in normal optimized; do
            flags=()
            # This group consists entirely of stdlib bodies without source lines.
            if [[ $fixture != reserve ]]; then flags+=(--debug-lines); fi
            if [[ $fixture == call || $fixture == operands ]]; then flags+=(--sites); fi
            if [[ $fixture == flow ]]; then flags+=(--defer queue_cleanup --mixed-pairs private_); fi
            case "$fixture" in
                new|scan|division|literal|value|reserve|fill|buffers|columns|encode|references|move|rows|prepend|extend|shifted)
                    flags+=(--defer queue_cleanup) ;;
            esac
            if [[ $mode == optimized ]]; then flags+=(--optimize); fi
            scripts/archive-object.sh "$archive" --closure "$names" "$arch" \
                "$work/code.o" --coil-unwind panic --unwind-tables "${flags[@]}" \
                2>"$work/$mode" || { cat "$work/$mode" >&2; exit 1; }
            objects=("$work/code.o")
            # Adding a Node variant can shift every later panic site. Check
            # against the emitted table for this build and compare modes below.
            if [[ $fixture == call ]]; then
                count=$(awk 'NF != 7 || $1 != NR - 1 || $2 != 0 {exit 1} END {print NR}' "$work/$mode")
                [[ $count -gt 0 ]]
                objects+=("-DCALL_SITE_COUNT=$count")
            elif [[ $fixture == operands ]]; then
                # The short Permute fails at value 7 of vector_operands.
                site=$(awk '$2 == 1 && $3 == 7 {print $1}' "$work/$mode")
                [[ $site =~ ^[0-9]+$ ]]
                objects+=("-DPERMUTE_SITE=$site")
            fi
            if [[ $fixture == emit ]]; then
                # The driver can inline every Code::finish call. Exercise the
                # same method through a stable test entry on the live buffer.
                scripts/archive-object.sh "$work/block.ccoil" --closure finish_buffer "$arch" \
                    "$work/finish.o" --coil-unwind panic --unwind-tables "${flags[@]}" \
                    2>>"$work/$mode" || { cat "$work/$mode" >&2; exit 1; }
                objects+=("$work/finish.o")
            fi
            scripts/run-linux-fixture.sh "$arch" "$work/test" "tests/self_$fixture.c" "${objects[@]}" || {
                status=$?
                echo "Self-emission failed for $arch $fixture ($mode), exit $status" >&2
                exit "$status"
            }
        done
        cmp "$work/normal" "$work/optimized"
    done
    echo "$arch passed Armature byte, word and constant emission, branch patching, register encoding, retained buffers, shared block construction, block and SSA insertion, call result selection, width normalization, operand queries, retained element scans, wide division detection, literal folding, integer comparisons, flow propagation, vector constructors, single and dual builder loops, packed bytes and booleans, borrowed, consumed and moved references, generic reference copies, integer range appends, shifted byte, integer and floating-point loads, nested constructors and helper failures"
done
