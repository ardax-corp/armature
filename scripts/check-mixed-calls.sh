#!/usr/bin/env bash
# Check retained leading Coil calls and the Armature continuation after them.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-calls.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_calls.coil)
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

continuations=(add_then_scale chain_calls literal_chain literal_branch mixed_branch pair_tail 'wide_tail$words'
               late_call arithmetic_calls selected_call converted_calls)
helpers=(prefix_add prefix_multiply prefix_less prefix_diff prefix_flag prefix_pair 'prefix_wide$words')
for mode in mixed automatic baseline; do
    unset COIL_ARMATURE_LEAVES COIL_ARMATURE_TAILS COIL_ARMATURE_BLOCKS
    if [[ $mode == mixed ]]; then
        # Keep the callees on Coil's ordinary path in the explicit build.
        COIL_ARMATURE_LEAVES=$(IFS=,; echo "${continuations[*]},conditional_call")
        export COIL_ARMATURE_LEAVES
    elif [[ $mode == automatic ]]; then
        export COIL_ARMATURE_LEAVES='*'
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
    if [[ $mode == baseline ]]; then
        if grep -q '^armature: defined ' "$log"; then exit 1; fi
        continue
    fi
    for name in "${continuations[@]}"; do
        grep -Fq "armature: defined $name (" "$log"
        grep -Fq "armature: continuation $name (" "$log"
    done
    # Only divisor and product cross the boundary. The leading add still runs.
    grep -Fq "armature: continuation chain_calls (calls 2, inputs 2)" "$log"
    grep -Fq "armature: continuation literal_chain (calls 2, inputs 2)" "$log"
    grep -Fq "armature: continuation literal_branch (calls 3, inputs 2)" "$log"
    # The computed value before the first call and the last call result survive.
    grep -Fq "armature: continuation arithmetic_calls (calls 2, inputs 2)" "$log"
    grep -Fq "armature: continuation converted_calls (calls 2, inputs 3)" "$log"
    grep -Fq "armature: continuation selected_call (calls 2, inputs 2)" "$log"
    if grep -Eq '^armature: (defined|continuation) conditional_call ' "$log"; then exit 1; fi
done
grep -Fq 'armature: fallback conditional_call (' "$work/mixed.log"
for name in "${helpers[@]}"; do
    if grep -Fq "armature: defined $name (" "$work/mixed.log"; then exit 1; fi
    grep -Fq "armature: defined $name (" "$work/automatic.log"
done

check_case() {
    local status=$1 expected=$2 mode rc
    shift 2
    for mode in baseline mixed automatic; do
        rc=0
        "${runner[@]}" "$work/$mode" "$@" >"$work/$mode.out" 2>"$work/$mode.err" || rc=$?
        if [[ $rc != "$status" ]]; then
            echo "exit $rc in $mode for $*" >&2
            cat "$work/$mode.err" >&2
            exit 1
        fi
        if [[ $mode != baseline ]]; then
            # Include the entire diagnostic, with the original call and trap sites.
            cmp "$work/baseline.out" "$work/$mode.out"
            cmp "$work/baseline.err" "$work/$mode.err"
        elif [[ $status == 0 ]]; then
            printf '%s\n' "$expected" | cmp - "$work/baseline.out"
        else
            grep -q '^panic: .*mixed_calls[.]coil:' "$work/baseline.err"
            sed -n '2p' "$work/baseline.err" | grep -Fq "  in $expected at "
        fi
    done
}

max=9223372036854775807
check_case 0 -42 scale -9 2 6 0
check_case 1 prefix_add scale "$max" 1 2 0
check_case 1 add_then_scale scale "$max" 0 2 0
check_case 0 -10 chain -9 2 6 4
# A failed first or second call must win over division by zero in the suffix.
check_case 1 prefix_add chain "$max" 1 2 0
check_case 1 prefix_multiply chain "$max" 0 2 0
check_case 1 chain_calls chain 1 6 5 0
check_case 0 17 literal 10 0 0 5
check_case 0 -3 literal -14 0 0 2
check_case 1 prefix_add literal "$max" 0 0 0
check_case 1 prefix_multiply literal 9223372036854775800 0 0 0
check_case 1 literal_chain literal 10 0 0 0
# Product is INT64_MAX - 1. Only the final reuse of seven overflows.
check_case 1 literal_chain literal 3074457345618258595 0 0 1
check_case 0 11.75 literal-branch 0 0 0 0
check_case 0 -1.25 literal-branch -1 0 0 0
check_case 0 7.75 branch -9 2 0 0
check_case 0 2.0 branch 2 -9 0 0
check_case 0 false,-42 pair -9 2 6 0
check_case 0 true,42 pair 9 -2 6 0
check_case 1 prefix_pair pair "$max" 1 2 0
check_case 1 pair_tail pair "$max" 0 2 0
check_case 0 -42,-3.25,false wide -9 2 6 0
check_case 0 42,-3.25,true wide 9 -2 6 0
check_case 1 prefix_wide wide "$max" 1 2 0
check_case 1 wide_tail wide "$max" 0 2 0
check_case 0 16 late 3 4 7 0
check_case 1 late_call late "$max" 2 0 0
check_case 0 30 arithmetic 4 3 2 5
check_case 0 32 arithmetic -5 2 -3 1
# Overflow before, inside, between, inside and after the two direct calls.
check_case 1 arithmetic_calls arithmetic "$max" 2 1 -1
check_case 1 prefix_add arithmetic "$max" 1 1 -1
check_case 1 arithmetic_calls arithmetic "$max" 1 0 -1
check_case 1 prefix_multiply arithmetic 4611686018427387904 1 2 0
check_case 1 arithmetic_calls arithmetic 4611686018427387904 1 1 1
check_case 0 -10 selected 2 7 4 0
check_case 0 7 selected 5 -3 1 0
check_case 1 selected_call selected -9223372036854775808 0 0 0
check_case 0 25 converted 7 3 1 0
check_case 0 -19 converted -7 2 2 0
check_case 0 "$max" converted "$max" 0 0 0
check_case 1 prefix_multiply converted "$max" 2 0 0
check_case 1 converted_calls converted "$max" 0 1 0
# Calls in separate conditional blocks stay on Coil. The untaken arm overflows.
check_case 0 "$max" conditional 2 9223372036854775805 0 0
check_case 0 "$max" conditional "$max" 1 0 0
echo "mixed Coil direct-call continuations passed"
