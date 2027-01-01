#!/usr/bin/env bash
# Compare borrowed scalar fields and the original managed field reader.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-fields.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_fields.coil)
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
        export COIL_ARMATURE_LEAVES=field_sum,field_scale,field_count
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
done
if grep -Eq '^armature: (continuation|defined) ' "$work/baseline.log"; then exit 1; fi
for name in field_sum field_scale; do
    grep -Fxq "armature: continuation $name (calls 0, inputs 2)" "$work/mixed.log"
    grep -Fq "armature: defined $name (" "$work/mixed.log"
done
grep -Fq 'armature: fallback field_count (' "$work/mixed.log"
if grep -Eq '^armature: (continuation|defined) field_count ' "$work/mixed.log"; then exit 1; fi

check_case() {
    local x=$1 bias=$2 expected=$3 status=0 mode rc
    if [[ $expected == overflow ]]; then status=1; fi
    for mode in baseline mixed; do
        rc=0
        "${runner[@]}" "$work/$mode" "$x" "$bias" >"$work/$mode.out" 2>"$work/$mode.err" || rc=$?
        if [[ $rc != "$status" ]]; then
            echo "exit $rc in $mode for $x $bias" >&2
            cat "$work/$mode.err" >&2
            exit 1
        fi
    done
    cmp "$work/baseline.out" "$work/mixed.out"
    cmp "$work/baseline.err" "$work/mixed.err"
    if [[ $status == 0 ]]; then
        printf '%s\n' "$expected" | cmp - "$work/baseline.out"
    else
        grep -q '^panic: integer overflow at .*mixed_fields[.]coil:' "$work/baseline.err"
        grep -q '^  in field_sum at .*mixed_fields[.]coil:' "$work/baseline.err"
        grep -q '^  in main at .*mixed_fields[.]coil:' "$work/baseline.err"
    fi
}

check_case -9 5 -13,3.75,3
check_case 7 -5 9,-3.25,3
check_case 4611686018427387903 1 9223372036854775807,3.75,3
# Multiplication in the wrapper, then addition in the scalar continuation.
check_case 4611686018427387904 -1 overflow
check_case 4611686018427387903 2 overflow
echo "mixed Coil borrowed scalar field continuations passed"
