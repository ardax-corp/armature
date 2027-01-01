#!/usr/bin/env bash
# Verify dispatch as well as behavior. A fallback-only build must fail.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}")
runner=()
case ${1:-} in
    "") ;;
    --aarch64)
        export CC=${CC:-aarch64-linux-gnu-gcc}
        options+=(--target aarch64-unknown-linux-gnu)
        runner=(qemu-aarch64)
        ;;
    *) echo "usage: $0 [--aarch64]" >&2; exit 2 ;;
esac
defined=(leaf_bits leaf_blend leaf_pick leaf_invert leaf_different leaf_stack
         needs_check needs_bool_check checked_chain checked_remainder checked_negate checked_power
         checked_bool checked_float checked_loop checked_float_loop
         pair_ii pair_if pair_ib pair_fi pair_ff pair_fb pair_bi pair_bf pair_bb
         checked_pair checked_stack_pair checked_loop_pair
         'wide_triple$words' 'checked_wide$words')
fallback=(fallback_print)
for mode in automatic mixed baseline; do
    unset COIL_ARMATURE_LEAVES COIL_ARMATURE_TAILS COIL_ARMATURE_BLOCKS COIL_ARMATURE_AUDIT
    if [[ $mode == automatic ]]; then
        export COIL_ARMATURE_LEAVES='*' COIL_ARMATURE_AUDIT=1
    elif [[ $mode == mixed ]]; then
        COIL_ARMATURE_LEAVES=$(IFS=,; echo "${defined[*]},${fallback[*]},absent_function")
        export COIL_ARMATURE_LEAVES
    fi
    "$compiler" "${options[@]}" adapters/fixtures/mixed.coil -o "$work/$mode" 2>"$work/$mode.log" || {
        cat "$work/$mode.log" >&2
        exit 1
    }
    cat "$work/$mode.log" >&2
    "${runner[@]}" "$work/$mode" >"$work/$mode.out"
done
if grep -q '^armature: defined ' "$work/baseline.log"; then exit 1; fi
grep -q '^armature: no compiled body named absent_function$' "$work/mixed.log"
grep -Eq '^armature: selected [1-9][0-9]* of [1-9][0-9]* package bodies$' "$work/automatic.log"
# The audit counts every refusal once, even when several checks apply.
awk '
    /^armature: audit / { declined += $3 }
    /^armature: selected / { if (!declined || declined + $3 != $5) exit 1; declined = 0 }
    END { if (declined) exit 1 }
' "$work/automatic.log"
if grep -q '^armature: audit ' "$work/mixed.log" "$work/baseline.log"; then exit 1; fi
for name in "${defined[@]}"; do
    grep -Fq "armature: defined $name (" "$work/automatic.log"
    grep -Fq "armature: defined $name (" "$work/mixed.log"
done
for name in "${fallback[@]}"; do
    if grep -q "^armature: defined $name " "$work/automatic.log"; then exit 1; fi
    grep -q "^armature: fallback $name " "$work/mixed.log"
done
printf '%s\n' 251 4.5 true false 107 251 245 255 -256 >"$work/expected.out"
cmp "$work/expected.out" "$work/baseline.out"
cmp "$work/baseline.out" "$work/mixed.out"
cmp "$work/baseline.out" "$work/automatic.out"
# Require the same runtime status, panic reason, failing source position
# and caller trace as Coil. The first failing operation wins.
check_case() {
    local want=$1 mode rc
    shift
    for mode in baseline mixed automatic; do
        rc=0
        "${runner[@]}" "$work/$mode" "$@" >"$work/$mode.stdout" 2>"$work/$mode.stderr" || rc=$?
        if [[ $rc != "$want" ]]; then
            echo "unexpected exit $rc in $mode for $*" >&2
            cat "$work/$mode.stderr" >&2
            exit 1
        fi
        if [[ $mode == baseline && $want == 1 ]]; then
            grep -q '^panic: .*mixed[.]coil:' "$work/$mode.stderr"
        elif [[ $mode != baseline ]]; then
            cmp "$work/baseline.stdout" "$work/$mode.stdout"
            cmp "$work/baseline.stderr" "$work/$mode.stderr"
        fi
    done
}
min=-9223372036854775808
# Check the payload independently of the agreement between compilers.
check_value() {
    local expected=$1
    shift
    check_case 0 "$@"
    printf '%s\n' "$expected" | cmp - "$work/baseline.stdout"
}
check_pairs() {
    local x=$1 y=$2 less=$3 other=$4
    check_case 0 pairs "$x" "$y" 0 0 0
    # The F64 pair reports whether the fields are NaN and negative zero.
    printf '%s\n' "$y,$x" "$x,-3.25" "$y,$other" "4.5,$y" true,true \
        "-1.25,$less" "$less,$x" "$other,7.75" "$other,$less" | cmp - "$work/baseline.stdout"
}
check_pairs "$min" 9223372036854775807 true false
check_pairs 4294967297 -7 false true
check_value 3,true checked-pair -4 7 0 0 0
check_value -1,false checked-pair 2 -3 0 0 0
check_case 1 checked-pair 9223372036854775807 1 0 0 0
check_value 22,+zero stack-pair 3 4 0 0 0
check_value -24,-zero stack-pair -9 2 0 0 0
check_case 1 stack-pair "$min" -1 0 0 0
check_value -3.25,-42 loop-pair 7 -6 0 0 0
check_value 0.25,0 loop-pair 0 "$min" 0 0 0
# The fourth addition overflows after three successful backedges.
check_case 1 loop-pair 4 2305843009213693952 0 0 0
# Check each result slot independently, including a full-width trailing
# word, then fail the first and second checked operations separately.
check_value true,-3.25,-1 triple "$min" 9223372036854775807 0 0 0
check_value false,-3.25,4294967298 triple 4294967297 3 0 0 0
check_value -4.5,4,true,-21 wide -3 7 0 0 0
check_value -4.5,4294967299,false,8589934594 wide 4294967297 2 0 0 0
check_case 1 wide 9223372036854775807 1 0 0 0
check_case 1 wide 4611686018427387904 2 0 0 0
check_value true bool -9 4 0 0 0
check_value false bool -9 9 0 0 0
check_case 1 bool 9223372036854775807 1 0 0 0
check_value -4.5 float -7 2 finite 0 0
check_value -zero float -7 2 zero 0 0
check_value +zero float 7 2 zero 0 0
check_value nan float 7 2 nan 0 0
check_case 1 float 7 0 nan 0 0
check_case 1 float "$min" -1 zero 0 0
check_case 0 chain 3 4 6 2 1
check_case 0 remainder "$min" -1 0 0 0
check_value 35 loop 5 7 0 0 0
check_value -77 loop 11 -7 0 0 0
check_value 0 loop 0 "$min" 0 0 0
check_value 0 loop -1 17 0 0 0
# The fourth positive addition overflows. The negative path reaches MIN
# exactly on the fourth iteration and first overflows on the fifth.
check_case 1 loop 4 2305843009213693952 0 0 0
check_value "$min" loop 4 -2305843009213693952 0 0 0
check_case 1 loop 5 -2305843009213693952 0 0 0
check_value 0.25 float-loop 0 3 0 0 0
check_value 7.75 float-loop 5 3 0 0 0
check_value -4.25 float-loop 3 -3 0 0 0
check_value -42 print 6 -7 0 0 0
check_case 0 power 2 10 0 0 0
check_case 0 power -2 63 0 0 0
check_case 1 power 2 -1 0 0 0
check_case 1 power 2 63 0 0 0
check_case 1 chain 9223372036854775807 1 2 0 64
check_case 1 chain 4611686018427387904 0 2 0 0
check_case 1 chain 1 0 1 0 0
check_case 1 chain "$min" 0 1 -1 0
check_case 1 chain 1 0 1 1 64
check_case 1 chain 1 0 1 1 -1
check_case 1 subtract "$min" 0 0 0 0
check_case 1 remainder 42 0 0 0 0
check_case 1 negate "$min" 0 0 0 0
# A chain of 1100 floating additions exceeds the old 1024-value limit,
# but only the running sum and delta must stay live between instructions.
{
    printf '%s\n' 'use io::sync::println;' '#[inline(never)]' 'fn long_leaf(float value, float delta) -> float {'
    for ((i=0; i<1100; ++i)); do echo '    value = value + delta;'; done
    printf '%s\n' '    return value;' '}' 'fn main() { println(long_leaf(0.5, 0.25).show())?; }'
} >"$work/long_leaf.coil"
COIL_ARMATURE_LEAVES=long_leaf "$compiler" "${options[@]}" "$work/long_leaf.coil" \
    -o "$work/long_leaf" 2>"$work/long_leaf.log" || { cat "$work/long_leaf.log" >&2; exit 1; }
cat "$work/long_leaf.log" >&2
grep -Fq 'armature: defined long_leaf (' "$work/long_leaf.log"
"${runner[@]}" "$work/long_leaf" >"$work/long_leaf.out"
printf '275.5\n' | cmp - "$work/long_leaf.out"
echo "mixed Coil package passed"
