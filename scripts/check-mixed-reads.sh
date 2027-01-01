#!/usr/bin/env bash
# Compare borrowed scalar array reads and the original managed row reader.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-reads.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=${ARMATURE_MIXED_COMPILER:-target/mixed-build/debug/coil}
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_reads.coil)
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
        export COIL_ARMATURE_LEAVES=read_order,read_remaining,read_scale,read_sum,read_row
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
done
if grep -Eq '^armature: (continuation|defined) ' "$work/baseline.log"; then exit 1; fi
for name in read_order read_remaining read_scale read_sum; do
    grep -Eq "^armature: continuation $name [(]calls 0, inputs [1-9][0-9]*[)]$" "$work/mixed.log"
    grep -Fq "armature: defined $name (" "$work/mixed.log"
done
grep -Fq 'armature: fallback read_row (' "$work/mixed.log"
if grep -Eq '^armature: (continuation|defined) read_row ' "$work/mixed.log"; then exit 1; fi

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
        grep -q "^panic: $expected at .*mixed_reads[.]coil:" "$work/baseline.err"
        grep -q "^  in $frame at .*mixed_reads[.]coil:" "$work/baseline.err"
        grep -q '^  in main at .*mixed_reads[.]coil:' "$work/baseline.err"
    fi
}

check_case 3.75,3,2 scale 0 0
check_case -1.75,2,3 scale 1 0
check_case 1985229328 order 0 1
check_case 3970458656 order 0 0
# Fail at the first and last reads of the eight-element window.
check_case 'index out of bounds' order -1 1 read_order
check_case 'index out of bounds' order 1 1 read_order
check_case -16 sum 1 -9
check_case 9223372036854775807 sum 0 4611686018427387903
# The wrapper multiplication must fail before the invalid read. A valid
# multiply can still fail at the read or at the final Armature addition.
check_case 'integer overflow' sum 2 4611686018427387904 read_sum
check_case 'index out of bounds' sum 2 4611686018427387903 read_sum
check_case 'integer overflow' sum 1 4611686018427387903 read_sum
echo "mixed Coil borrowed scalar array reads passed"
