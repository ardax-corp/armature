#!/usr/bin/env bash
# Check that pending drops run before arithmetic in a projected block.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-release.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-16777216}
compiler=${ARMATURE_MIXED_COMPILER:-target/mixed-build/debug/coil}
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_release.coil)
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
if grep -q '^armature: return tail ' "$work/baseline.log"; then exit 1; fi
# A deferred poll inside the literal suffix forces ordinary lowering.
# The same arithmetic with a parameter starts after the poll and can run.
if grep -q '^armature: return tail after_release ' "$work/mixed.log"; then exit 1; fi
grep -Eq '^armature: return tail after_poll block [0-9]+ [(][1-9][0-9]* bytes[)]$' "$work/mixed.log"

check_case() {
    local kind=$1 frame=$2 x=$3 status=$4 mode rc
    for mode in baseline mixed; do
        rc=0
        # Merge stdout and stderr to compare the order of the drop and panic.
        "${runner[@]}" "$work/$mode" "$kind" "$x" >"$work/$mode.out" 2>&1 || rc=$?
        if [[ $rc != "$status" ]]; then
            cat "$work/$mode.out" >&2
            exit 1
        fi
    done
    cmp "$work/baseline.out" "$work/mixed.out"
    if [[ $status == 0 ]]; then
        printf 'drop %s\n46\n' "$x" | cmp - "$work/mixed.out"
    else
        test "$(head -n 1 "$work/mixed.out")" = "drop $x"
        test "$(grep -c '^drop ' "$work/mixed.out")" = 1
        grep -q '^panic: integer overflow at .*mixed_release[.]coil:' "$work/mixed.out"
        grep -q "^  in $frame at .*mixed_release[.]coil:" "$work/mixed.out"
        grep -q '^  in main at .*mixed_release[.]coil:' "$work/mixed.out"
    fi
}

check_case literal after_release 7 0
check_case literal after_release 9223372036854775807 1
check_case argument after_poll 7 0
check_case argument after_poll 9223372036854775807 1
echo "mixed Coil finalizer ordering passed"
