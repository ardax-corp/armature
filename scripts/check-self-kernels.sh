#!/usr/bin/env bash
# Recompile all three instruction encoders together, once per host and mode.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$1
shift
names=armature::Code::arm_constant,armature::Code::x86_constant,armature::Code::x86_rr
for module in x64 a64 rv64; do
    for method in frame_change stack_word patch ret fp_const fp_convert fp_binary; do
        names+=",armature::$module::$method"
    done
done
names+=,armature::x64::relative_jump,armature::a64::copy_reg,armature::a64::conditional_jump
names+=,armature::a64::jump,armature::a64::resolve
names+=,armature::rv64::constant,armature::rv64::jump,armature::rv64::resolve
patch=$(target/archive-build/debug/armature-select "$work/driver.ccoil" --closure \
    armature::x64::patch "$work/patch.cnmir")
python3 -B testing/conditional_field.py "$work/patch.cnmir" "$patch"
for host in "$@"; do
    for mode in normal optimized; do
        obj="$work/$host-$mode-emitters.o"
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        scripts/archive-object.sh "$work/driver.ccoil" --closure "$names" "$host" "$obj" \
            --coil-unwind panic --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode" || { cat "$work/$mode" >&2; exit 1; }
        for fixture in rvconstant rvbranch; do
            scripts/run-linux-fixture.sh "$host" "$work/test" "tests/self_$fixture.c" "$obj"
        done
        for module in x64 a64 rv64; do
            case $module in
                x64) arch=x86_64; generator=x86 ;;
                a64) arch=aarch64; generator=a64 ;;
                rv64) arch=riscv64; generator=rv ;;
            esac
            for symbol in select_word mixed_scale; do
                source="tests/self_${generator}emit.c"
                if [[ $symbol == mixed_scale ]]; then source=tests/self_fpemit.c; fi
                raw="$work/$arch-$symbol-$host-$mode.bin"
                scripts/run-linux-fixture.sh "$host" "$work/generate" "-DEMITTER=\"$module\"" \
                    "$source" tests/write_report.S "$obj" >"$raw"
                cmp "$work/$arch-$symbol-x86_64-normal.bin" "$raw"
            done
        done
    done
    cmp "$work/normal" "$work/optimized"
    echo "$host recompiled all three integer and floating-point emitters"
done

# Execute the optimized self-target output on every available architecture.
for arch in "$@"; do
    for symbol in select_word mixed_scale; do
        raw="$work/$arch-$symbol-$arch-optimized.bin"
        printf '.text\n.balign 4\n.globl %s\n%s:\n.incbin "%s"\n.section .note.GNU-stack,""\n' \
            "$symbol" "$symbol" "$raw" >"$work/generated.S"
        test=tests/self_select_word.c
        if [[ $symbol == mixed_scale ]]; then test=tests/self_fprun.c; fi
        scripts/run-linux-fixture.sh "$arch" "$work/run" "$test" "$work/generated.S"
    done
    echo "$arch executed both kernels from its recompiled emitters"
done
