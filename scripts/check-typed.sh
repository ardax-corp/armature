#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. No Coil frontend required.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_host.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/host"

scripts/check-typed-cache.sh
scripts/check-typed-text.sh
scripts/check-typed-versions.sh
scripts/check-typed-ranges.sh
scripts/check-typed-tables.sh "$@"
scripts/check-typed-varargs.sh "$@"
scripts/check-typed-status.sh "$@"
scripts/check-typed-projection.sh "$@"
scripts/check-typed-vararg-unwind.sh "$@"
scripts/check-typed-unwind.sh "$@"
scripts/check-typed-owners.sh "$@"
scripts/check-guard-cleanup.sh "$@"
scripts/check-pair-guard.sh "$@"
scripts/check-range-guards.sh "$@"
scripts/check-power-guards.sh "$@"

if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then scripts/export-windows-unwind.sh; fi

compare_workers() {
    local arch=$1 flags=$2 mode=$3 jobs=$4 serial=$5
    "$work/host" "$arch" "$flags" "$mode" "$jobs" >"$work/workers.o"
    cmp "$serial" "$work/workers.o"
}

# Exercise optimization and unwind independently, plus both budget limits.
for flags in 1 2; do
    "$work/host" x86_64 "$flags" debug >"$work/serial.o"
    for jobs in 1 3 255; do
        compare_workers x86_64 "$flags" debug "$jobs" "$work/serial.o"
    done
done
# Exception cleanup keeps serial lowering even when workers are requested.
for flags in 2 3; do
    "$work/host" x86_64 "$flags" throwing >"$work/serial.o"
    compare_workers x86_64 "$flags" throwing 2 "$work/serial.o"
done

run_memory() {
    local arch=$1 name=$2 flags=$3
    local options=()
    if [[ $arch == x86_64 && ${ARMATURE_INSPECT_LOOPS:-0} == 1 ]]; then
        options=(-no-pie) # linked.py loads fixed-address executables.
    fi
    scripts/run-linux-fixture.sh "$arch" "$work/$name" "${options[@]}" \
        tests/typed_memory_run.c "$work/$name.o"
    if [[ ${ARMATURE_INSPECT_LOOPS:-0} == 1 && $flags != 0 ]]; then
        python3 -B tests/typed_loop.py "$arch" "$work/$name" "$flags"
    fi
}

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    execute=0
    if [[ $arch == x86_64 || ( ${1:-} == --cross && ( $arch == aarch64 || $arch == riscv64 ) ) ]]; then
        execute=1
    fi
    for flags in 0 3; do
        obj="$work/$arch.o"
        "$work/host" "$arch" "$flags" >"$obj"
        test -s "$obj"
        "$work/host" "$arch" "$flags" debug >"$work/debug.o"
        test -s "$work/debug.o"
        "$work/host" "$arch" "$flags" scalars >"$work/scalars.o"
        test -s "$work/scalars.o"
        "$work/host" "$arch" "$flags" select >"$work/select.o"
        compare_workers "$arch" "$flags" select 2 "$work/select.o"
        "$work/host" "$arch" "$flags" ffi >"$work/ffi.o"
        test -s "$work/ffi.o"
        "$work/host" "$arch" "$flags" pairs >"$work/pairs.o"
        test -s "$work/pairs.o"
        "$work/host" "$arch" "$flags" args >"$work/args.o"
        test -s "$work/args.o"
        "$work/host" "$arch" "$flags" compact >"$work/compact.o"
        test -s "$work/compact.o"
        "$work/host" "$arch" "$flags" switch >"$work/switch.o"
        test -s "$work/switch.o"
        "$work/host" "$arch" "$flags" moves >"$work/moves.o"
        test -s "$work/moves.o"
        "$work/host" "$arch" "$flags" memory >"$work/memory.o"
        test -s "$work/memory.o"
        # Forward calls, trap rows and indirect calls must retain serial offsets.
        compare_workers "$arch" "$flags" plain 3 "$obj"
        compare_workers "$arch" "$flags" debug 3 "$work/debug.o"
        compare_workers "$arch" "$flags" memory 2 "$work/memory.o"
        "$work/host" "$arch" "$flags" vectors >"$work/vectors.o"
        test -s "$work/vectors.o"
        "$work/host" "$arch" "$flags" widths >"$work/widths.o"
        "$work/host" "$arch" "$flags" wide >"$work/wide.o"
        if [[ $arch != x86_64-windows ]]; then
            "$work/host" "$arch" "$flags" wideabi >"$work/wideabi.o"
        fi
        if [[ $arch == riscv64 || $arch == riscv64+v ]]; then
            "$work/host" "$arch" "$((flags & 1))" vector-text >"$work/vector-text.S"
            if [[ ${1:-} == --cross ]]; then
                cpu=rv64,v=false
                if [[ $arch == riscv64+v ]]; then cpu=rv64,v=true,vlen=128,vext_spec=v1.0; fi
                QEMU_CPU=$cpu scripts/run-linux-fixture.sh riscv64 "$work/vector-text" \
                    tests/typed_vector_run.c "$work/vector-text.S"
                if [[ $arch == riscv64+v ]]; then
                    qemu-riscv64 -cpu rv64,v=true,vlen=512,vext_spec=v1.0 "$work/vector-text"
                fi
            fi
        fi
        if [[ $arch == riscv64+v && ${1:-} == --cross ]]; then
            QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0 scripts/run-linux-fixture.sh \
                riscv64 "$work/vectors" tests/typed_vector_run.c "$work/vectors.o"
            qemu-riscv64 -cpu rv64,v=true,vlen=512,vext_spec=v1.0 "$work/vectors"
            QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0 scripts/run-linux-fixture.sh \
                riscv64 "$work/moves" tests/typed_move_run.c "$work/moves.o"
            QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0 scripts/run-linux-fixture.sh \
                riscv64 "$work/switch" tests/typed_switch_run.c "$work/switch.o"
        fi
        "$work/host" "$arch" "$flags" slots >"$work/slots.o"
        test -s "$work/slots.o"
        "$work/host" "$arch" "$flags" managed_stack >"$work/managed_stack.o"
        "$work/host" "$arch" "$flags" handles >"$work/handles.o"
        "$work/host" "$arch" "$flags" fallible >"$work/fallible.o"
        "$work/host" "$arch" "$flags" acquire >"$work/acquire.o"
        "$work/host" "$arch" "$flags" cleanup >"$work/cleanup.o"
        "$work/host" "$arch" "$flags" handles-raw >"$work/handles-raw.o"
        cmp "$work/handles.o" "$work/handles-raw.o"
        "$work/host" "$arch" "$flags" division >"$work/division.o"
        # The managed result is a regular C struct on every target.
        # Enable exception cleanup only in the Linux unwind suite.
        if [[ $arch == *-* ]]; then
            "$work/host" "$arch" "$((flags & 1))" managed_pairs >"$work/managed_pairs.o"
            test -s "$work/managed_pairs.o"
        fi
        # The native CI jobs link these with their own platform C compiler.
        if [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            if [[ $arch != x86_64-windows ]]; then
                cp "$work/wideabi.o" "$ARMATURE_TYPED_FIXTURES/$arch-wideabi-$flags.o"
            fi
            for group in args pairs compact memory moves switch slots vectors wide widths handles fallible acquire cleanup managed_pairs managed_stack; do
                cp "$work/$group.o" "$ARMATURE_TYPED_FIXTURES/$arch-$group-$flags.o"
            done
            # These release their owners when a C++ exception passes.
            if [[ $arch == *-macos ]] && ((flags & 2)); then
                for group in throwing conditional pair_cleanup managed_pairs; do
                    for mode in 2 3; do
                        "$work/host" "$arch" "$mode" "$group" >"$ARMATURE_TYPED_FIXTURES/$arch-unwind_$group-$mode.o"
                    done
                done
            fi
        fi
        if [[ $arch != *-* ]]; then
            "$work/host" "$arch" "$flags" slots-plain >"$work/slots-plain.o"
            "$work/host" "$arch" "$flags" moves-plain >"$work/moves-plain.o"
            "$work/host" "$arch" "$flags" memory-plain >"$work/memory-plain.o"
            "$work/host" "$arch" "$flags" args-plain >"$work/args-plain.o"
            "$work/host" "$arch" "$flags" division-plain >"$work/division-plain.o"
            "$work/host" "$arch" "$flags" fallible-plain >"$work/fallible-plain.o"
            "$work/host" "$arch" "$flags" cleanup-plain >"$work/cleanup-plain.o"
            readelf -Ws "$work/ffi.o" >"$work/symbols"
            for name in host_combine host_record host_stack host_test; do
                grep -Eq "UND[[:space:]]+$name$" "$work/symbols"
            done
            if grep -q prototype_only "$work/symbols"; then
                echo "callback signature emitted a link dependency" >&2
                exit 1
            fi
            "$work/host" "$arch" "$flags" ffi-plain >"$work/ffi-plain.o"
            "$work/host" "$arch" "$flags" compact-plain >"$work/compact-plain.o"
            python3 -B testing/typed_lines.py "$arch" "$flags" "$obj" "$work/debug.o" \
                "$work/ffi-plain.o" "$work/ffi.o" "$work/compact-plain.o" "$work/compact.o" \
                "$work/args-plain.o" "$work/args.o" "$work/memory-plain.o" "$work/memory.o" \
                "$work/slots-plain.o" "$work/slots.o" "$work/division-plain.o" "$work/division.o" \
                "$work/fallible-plain.o" "$work/fallible.o" "$work/cleanup-plain.o" "$work/cleanup.o" \
                "$work/moves-plain.o" "$work/moves.o"
        fi
        if (( execute )); then
            "$work/host" "$arch" "$flags" checked >"$work/checked.o"
            scripts/run-linux-fixture.sh "$arch" "$work/checked" tests/typed_checked_run.c "$work/checked.o"
            if [[ $arch == x86_64 && $flags == 3 ]]; then
                scripts/run-linux-fixture.sh "$arch" "$work/walk" -DWALK_CLEANUP \
                    -fasynchronous-unwind-tables -fomit-frame-pointer tests/typed_cleanup_run.c "$work/cleanup.o"
            fi
            python3 -B testing/typed_widths.py "$arch" "$work/widths" "$work/widths.o"
            python3 -B testing/typed_division.py "$arch" "$work/division" "$work/division.o"
            scripts/run-linux-fixture.sh "$arch" "$work/compact" tests/typed_compact_run.c "$work/compact.o"
            scripts/run-linux-fixture.sh "$arch" "$work/args" tests/typed_arg_run.c "$work/args.o"
            scripts/run-linux-fixture.sh "$arch" "$work/vectors" tests/typed_vector_run.c "$work/vectors.o"
            scripts/run-linux-fixture.sh "$arch" "$work/wide" tests/typed_wide_run.c "$work/wide.o"
            python3 -B testing/typed_divmod.py "$arch" "$work/divmod" "$work/wide.o"
            scripts/run-linux-fixture.sh "$arch" "$work/wideabi" tests/typed_wideabi_run.c "$work/wideabi.o"
            run_memory "$arch" memory "$flags"
            scripts/run-linux-fixture.sh "$arch" "$work/switch" tests/typed_switch_run.c "$work/switch.o"
            scripts/run-linux-fixture.sh "$arch" "$work/moves" tests/typed_move_run.c "$work/moves.o"
            scripts/run-linux-fixture.sh "$arch" "$work/slots" tests/typed_slot_run.c "$work/slots.o"
            scripts/run-linux-fixture.sh "$arch" "$work/managed_stack" tests/typed_managed_stack_run.c "$work/managed_stack.o"
            scripts/run-linux-fixture.sh "$arch" "$work/handles" tests/typed_handle_run.c "$work/handles.o"
            scripts/run-linux-fixture.sh "$arch" "$work/fallible" tests/typed_fallible_run.c "$work/fallible.o"
            scripts/run-linux-fixture.sh "$arch" "$work/acquire" tests/typed_acquire_run.c "$work/acquire.o"
            scripts/run-linux-fixture.sh "$arch" "$work/cleanup" tests/typed_cleanup_run.c "$work/cleanup.o"
            scripts/run-linux-fixture.sh "$arch" "$work/pairs" tests/typed_pair_run.c "$work/pairs.o"
            scripts/run-linux-fixture.sh "$arch" "$work/ffi" tests/typed_ffi_run.c "$work/ffi.o"
            scripts/run-linux-fixture.sh "$arch" "$work/select" tests/typed_select_run.c "$work/select.o"
            scripts/run-linux-fixture.sh "$arch" "$work/scalars" tests/typed_scalar_run.c "$work/scalars.o"
            scripts/run-linux-fixture.sh "$arch" "$work/run" tests/typed_run.c "$obj"
        fi
        if [[ $arch != *-* && $flags == 0 ]]; then
            # Compare flags 0 and 1 so both objects omit unwind prologues.
            "$work/host" "$arch" 1 slots >"$work/slots-opt.o"
            "$work/host" "$arch" 1 handles >"$work/handles-opt.o"
            "$work/host" "$arch" 1 fallible >"$work/fallible-opt.o"
            "$work/host" "$arch" 1 memory >"$work/memory-opt.o"
            "$work/host" "$arch" 1 compact >"$work/compact-opt.o"
            if (( execute )); then
                run_memory "$arch" memory-opt 1
                scripts/run-linux-fixture.sh "$arch" "$work/slots-opt" tests/typed_slot_run.c "$work/slots-opt.o"
                scripts/run-linux-fixture.sh "$arch" "$work/handles-opt" tests/typed_handle_run.c "$work/handles-opt.o"
                scripts/run-linux-fixture.sh "$arch" "$work/fallible-opt" tests/typed_fallible_run.c "$work/fallible-opt.o"
                scripts/run-linux-fixture.sh "$arch" "$work/compact-opt" tests/typed_compact_run.c "$work/compact-opt.o"
            fi
            python3 -B testing/typed_records.py "$arch" "$work/compact.o" "$work/compact-opt.o" \
                "$work/memory.o" "$work/memory-opt.o" "$work/slots.o" "$work/slots-opt.o"
        fi
        if [[ $arch == x86_64 ]]; then
            cc -O2 -DTEST_TRAP tests/typed_run.c "$obj" -o "$work/trap"
            cc -O2 -DTEST_TRAP tests/typed_switch_run.c "$work/switch.o" -o "$work/switch-trap"
            python3 - "$work/trap" "$work/switch-trap" <<'PY'
import resource
import signal
import subprocess
import sys

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
for path in sys.argv[1:]:
    assert subprocess.run([path]).returncode == -signal.SIGILL, path
PY
        fi
    done
    # Measure the optimized leaf and callback wrapper, without unwind prologues or padding.
    case "$arch" in
        x86_64) limit=12; shuffle_limit=108 ;;
        aarch64) limit=24; shuffle_limit=80 ;;
        riscv64|riscv64+v) limit=12; shuffle_limit=84 ;;
        *) limit=0 ;;
    esac
    if (( limit )); then
        "$work/host" "$arch" 1 args >"$work/leaf.o"
        size=$(readelf -Ws "$work/leaf.o" | awk '$8 == "typed_mix" {print $3}')
        if [[ ! $size =~ ^[1-9][0-9]*$ ]] || (( size > limit )); then
            echo "$arch typed_mix size ${size:-missing}, expected 1..$limit bytes" >&2
            exit 1
        fi
        size=$(readelf -Ws "$work/leaf.o" | awk '$8 == "typed_shuffle" {print $3}')
        if [[ ! $size =~ ^[1-9][0-9]*$ ]] || (( size > shuffle_limit )); then
            echo "$arch typed_shuffle size ${size:-missing}, expected 1..$shuffle_limit bytes" >&2
            exit 1
        fi
    fi
    echo "$arch typed standalone emission passed"
done
