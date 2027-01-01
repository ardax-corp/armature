#!/usr/bin/env bash
# Compare scalar return tails with the original Coil control flow and diagnostics.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-tails.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=${ARMATURE_MIXED_COMPILER:-target/mixed-build/debug/coil}
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_tails.coil)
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
        export COIL_ARMATURE_TAILS=1
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
done
if grep -q '^armature: return tail ' "$work/baseline.log"; then exit 1; fi
# Both arms of tail_flag must have distinct installed implementations.
for name in tail_score tail_flag; do
    expected=1
    if [[ $name == tail_flag ]]; then expected=2; fi
    grep -E "^armature: return tail $name block [0-9]+ [(][1-9][0-9]* bytes[)]$" "$work/mixed.log" \
        | awk '{print $6}' | sort -u >"$work/blocks"
    test "$(wc -l <"$work/blocks")" -eq "$expected"
done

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
        grep -q "^panic: $expected at .*mixed_tails[.]coil:" "$work/baseline.err"
        grep -q "^  in $frame at .*mixed_tails[.]coil:" "$work/baseline.err"
        grep -q '^  in main at .*mixed_tails[.]coil:' "$work/baseline.err"
    fi
}

check_case 8 score 0 8
check_case -33 score 1 -2
check_case 132 score 3 5
check_case -67 score 2 -9
# Overflow in the first multiply and in the final addition, respectively.
check_case 'integer overflow' score 3 9223372036854775807 tail_score
check_case 'integer overflow' score 3 330000000000000000 tail_score
# Bounds failures must win over the arithmetic in the unentered tails.
check_case 'index out of bounds' score 4 9223372036854775807 tail_score
check_case 'index out of bounds' flag 3 9223372036854775807 tail_flag
check_case false flag -2 -2
check_case true flag -2 7
check_case false flag 1 -2
check_case true flag 2 -2
check_case 'integer overflow' flag -2 9223372036854775807 tail_flag
check_case 'integer overflow' flag 1 9223372036854775807 tail_flag
echo "mixed Coil scalar return tails passed"
