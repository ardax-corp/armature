#!/usr/bin/env bash
# Compare scalar branches and jumps with the original Coil control flow and diagnostics.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-branches.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=${ARMATURE_MIXED_COMPILER:-target/mixed-build/debug/coil}
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_branches.coil)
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

for mode in mixed baseline; do
    unset COIL_ARMATURE_LEAVES COIL_ARMATURE_TAILS COIL_ARMATURE_BLOCKS
    if [[ $mode == mixed ]]; then
        export COIL_ARMATURE_BLOCKS=1
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
done
if grep -Eq '^armature: (branch|jump) block ' "$work/baseline.log"; then exit 1; fi
grep -Eq '^armature: branch block branch_pick block [0-9]+ [(][1-9][0-9]* bytes[)]$' "$work/mixed.log"
grep -Eq '^armature: jump block jump_reduce block [0-9]+ [(][1-9][0-9]* bytes[)]$' "$work/mixed.log"

check_case() {
    local expected=$1 kind=$2 index=$3 x=$4 frame=${5:-} status=0 mode rc
    if [[ -n $frame ]]; then status=1; fi
    for mode in baseline mixed; do
        rc=0
        "${runner[@]}" "$work/$mode" "$kind" "$index" "$x" >"$work/$mode.out" 2>"$work/$mode.err" || rc=$?
        if [[ $rc != "$status" ]]; then
            echo "exit $rc in $mode for $kind $index $x" >&2
            cat "$work/$mode.err" >&2
            exit 1
        fi
    done
    cmp "$work/baseline.out" "$work/mixed.out"
    cmp "$work/baseline.err" "$work/mixed.err"
    if [[ $status == 0 ]]; then
        printf '%s\n' "$expected" | cmp - "$work/baseline.out"
    else
        grep -q "^panic: $expected at .*mixed_branches[.]coil:" "$work/baseline.err"
        grep -q "^  in $frame at .*mixed_branches[.]coil:" "$work/baseline.err"
        grep -q '^  in main at .*mixed_branches[.]coil:' "$work/baseline.err"
    fi
}

check_case 17 pick 0 8
check_case 29 pick 1 8
check_case 43 pick 0 -8
check_case 43 pick 0 0
# The left index is invalid for these right-hand reads.
check_case 31 pick -1 -8
check_case 71 pick 2 -8
check_case 71 pick 2 1
check_case 'index out of bounds' pick 2 8 branch_pick
check_case 'index out of bounds' pick 3 -8 branch_pick
# The first multiply and final addition overflow before either array read.
check_case 'integer overflow' pick 3 9223372036854775807 branch_pick
check_case 'integer overflow' pick 3 3000000000000000000 branch_pick
check_case -4 reduce -4 9223372036854775807
check_case -1 reduce 5 1
check_case 0 reduce 5 2
check_case -1 reduce 42 2
check_case 0 reduce 63 1
# One even step precedes the failing odd step. With the smaller factor,
# the product fits and only the following addition fails.
check_case 'integer overflow' reduce 6 9223372036854775807 jump_reduce
check_case 'integer overflow' reduce 6 3074457345618258602 jump_reduce
echo "mixed Coil scalar branches and jumps passed"
