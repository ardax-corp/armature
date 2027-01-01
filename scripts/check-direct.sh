#!/usr/bin/env bash
# Compare Coil's captured and archived MIR through the public typed interface.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/direct.coil
roots=typed_accumulate,typed_compare,typed_scale,typed_different
roots+=,typed_checked_add,typed_checked_sub,typed_checked_mul,typed_checked_neg
roots+=,typed_checked_div,typed_checked_rem,typed_checked_left,typed_checked_right,typed_series
roots+=,typed_pick_int,typed_pick_float,typed_pick_bool,typed_truncate,typed_checked_choices,typed_flag_word
roots+=,typed_checked_power,typed_two_powers
"${COIL:-coil}" compile --auto-par off --fold-calls off "$src" -o "$work/direct.ccoil"
for bad in "--jobs" "--typed --jobs 0" "--typed --jobs 256" "--typed --jobs 1 --jobs 2" "--jobs 2"; do
    read -ra args <<< "$bad"
    if "$host" "$work/direct.ccoil" "$roots" x86_64 "${args[@]}" >"$work/bad.o" 2>"$work/error"; then
        echo "unexpected success with $bad" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -q -- '--jobs' "$work/error"
done
# Keep the checked loop below its former continuation-block size. A
# redundant boolean conversion used to hide both comparisons from CMOV/CSEL.
choices=typed_pick_int,typed_pick_bool,typed_pick_float,typed_checked_choices
for arch in x86_64 aarch64 riscv64; do
    case "$arch" in
        x86_64) limit=175 ;;
        aarch64) limit=167 ;;
        riscv64) limit=192 ;;
    esac
    for mode in archive typed; do
        options=(--optimize --unwind-tables)
        if [[ $mode == typed ]]; then options+=(--typed); fi
        obj="$work/$arch-$mode-choices.o"
        "$host" "$work/direct.ccoil" "$choices" "$arch" "${options[@]}" >"$obj"
        bytes=$(readelf -Ws "$obj" | awk '$4 == "FUNC" && $8 == "typed_checked_choices" {print $3}')
        echo "$arch $mode checked choices: $bytes bytes (limit $limit)"
        [[ $bytes =~ ^[1-9][0-9]*$ && $bytes -le $limit ]]
    done
done
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=()
        if [[ $flags == 3 ]]; then options=(--optimize --unwind-tables --debug-lines); fi
        obj="$work/$arch-$flags.o"
        "$host" "$work/direct.ccoil" "$roots" "$arch" --typed "${options[@]}" >"$obj"
        "$host" "$work/direct.ccoil" "$roots" "$arch" --typed --jobs 3 "${options[@]}" >"$work/parallel.o"
        cmp "$obj" "$work/parallel.o"
        if [[ $flags == 3 ]]; then
            "$host" --source "$src" "$roots" "$arch" --typed --jobs 2 "${options[@]}" >"$work/source.o"
            cmp "$obj" "$work/source.o"
            if [[ $arch != *-* ]]; then
                readelf -wL "$obj" >"$work/decoded"
                for line in 12 35; do
                    grep -Eq "direct[.]coil[[:space:]]+$line[[:space:]]" "$work/decoded"
                done
            fi
        fi
        if [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            cp "$obj" "$ARMATURE_TYPED_FIXTURES/$arch-direct-$flags.o"
        fi
        if [[ $arch == x86_64 || ( ${1:-} == --cross && $arch != *-* ) ]]; then
            # Run both handoffs against the same arithmetic and rounding checks.
            "$host" "$work/direct.ccoil" "$roots" "$arch" "${options[@]}" >"$work/reference.o"
            for input in "$obj" "$work/reference.o"; do
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_run.c "$input"
            done
        fi
    done
    if [[ $arch == x86_64 || ( ${1:-} == --cross && ( $arch == aarch64 || $arch == riscv64 ) ) ]]; then
        roots_with_combo="$roots,typed_checked_combo,typed_checked_wrapped"
        "$host" "$work/direct.ccoil" "$roots_with_combo" "$arch" report --typed --optimize --unwind-tables >"$work/shared.o"
        options=(--optimize --unwind-tables --debug-lines)
        "$host" "$work/direct.ccoil" "$roots_with_combo" "$arch" report --typed "${options[@]}" >"$work/traps.o"
        "$host" "$work/direct.ccoil" "$roots_with_combo" "$arch" report "${options[@]}" >"$work/reference.o"
        python3 -B testing/typed_overflow.py "$arch" "$work/run" "$work/traps.o" "$work/reference.o" "$work/shared.o"
    fi
    echo "$arch direct typed handoff passed"
done
if "$host" "$work/direct.ccoil" typed_checked_add x86_64 typed_checked_add --typed >"$work/bad.o" 2>"$work/error"; then
    echo "expected rejection of duplicate reporter" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -q 'separate trap reporter' "$work/error"

# Use the existing target math ABI. No host math operation runs at compile time.
math=adapters/fixtures/math_ops.coil
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off "$math" -o "$work/math.ccoil"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    opts=(power_of,remainder_of,power_mod "$arch" --typed --libm --optimize --debug-lines --unwind-tables)
    "$host" "$work/math.ccoil" "${opts[@]}" >"$work/math.o"
    if [[ $arch == *-* ]]; then continue; fi
    readelf -rW "$work/math.o" >"$work/relocs"
    for symbol in pow fmod; do
        test "$(grep -c " $symbol " "$work/relocs")" -eq 2
    done
    readelf -wL "$work/math.o" >"$work/decoded"
    grep -Eq 'math_ops[.]coil +16 ' "$work/decoded"
    if [[ $arch == x86_64 ]]; then
        "$host" --source --root "$stdlib" "$math" "${opts[@]}" >"$work/source.o"
        cmp "$work/math.o" "$work/source.o"
        scripts/run-linux-fixture.sh "$arch" "$work/run" tests/math_ops.c "$work/math.o" -lm
    fi
    if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" -fno-builtin tests/typed_math_run.c "$work/math.o"
    fi
done
"$host" "$work/math.ccoil" remainder_of x86_64 report --typed --libm >"$work/one.o"
test "$(nm -u "$work/one.o" | awk '{print $NF}')" = fmod
for op in power_of remainder_of; do
    if "$host" "$work/math.ccoil" "$op" x86_64 --typed >"$work/bad.o" 2>"$work/error"; then
        echo "accepted unbound $op" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -q 'requires --libm' "$work/error"
done
if "$host" "$work/math.ccoil" power_of x86_64 pow --typed --libm >"$work/bad.o" 2>"$work/error"; then
    echo "expected rejection of conflicting math and reporter symbols" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -q 'conflicts with import' "$work/error"
echo "direct typed math imports passed"
scripts/check-direct-num.sh "$@"
scripts/check-direct-frozen.sh "$@"
scripts/check-direct-pairs.sh "$@"
scripts/check-direct-switch.sh "$@"
scripts/check-direct-callbacks.sh "$@"
scripts/check-direct-choices.sh "$@"
scripts/check-direct-captures.sh "$@"
scripts/check-direct-carried.sh "$@"
scripts/check-direct-factory.sh "$@"
scripts/check-direct-factory-choices.sh "$@"
scripts/check-direct-rolling.sh "$@"
scripts/check-direct-ffi.sh "$@"
scripts/check-direct-memory.sh "$@"
scripts/check-direct-atomics.sh "$@"
scripts/check-direct-handles.sh "$@"
scripts/check-borrow-joins.sh "$@"
scripts/check-borrow-joins-runtime.sh
scripts/check-direct-live.sh "$@"
scripts/check-direct-guards.sh "$@"
scripts/check-live-num.sh "$@"
scripts/check-direct-try-row.sh "$@"
scripts/check-direct-try-replace.sh "$@"
scripts/check-direct-try-keep.sh "$@"
scripts/check-direct-keep-unwind.sh
scripts/check-direct-cleanup.sh "$@"
