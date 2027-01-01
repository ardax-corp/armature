#!/usr/bin/env bash
# Compare boxed enum tag classifiers and the original payload reader.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-tags.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_tags.coil)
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
        export COIL_ARMATURE_LEAVES=tag_width,tag_flag,tag_payload
    fi
    log="$work/$mode.log"
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$log" || { cat "$log" >&2; exit 1; }
    cat "$log" >&2
done
if grep -Eq '^armature: (projected|defined) ' "$work/baseline.log"; then exit 1; fi
for name in tag_width tag_flag; do
    grep -Fxq "armature: projected $name (enum tag)" "$work/mixed.log"
    grep -Fq "armature: defined $name (" "$work/mixed.log"
done
grep -Fq 'armature: fallback tag_payload (' "$work/mixed.log"
if grep -Eq '^armature: (projected|defined) tag_payload ' "$work/mixed.log"; then exit 1; fi

check_case() {
    local tag=$1 offset=$2 expected=$3 status=0 mode rc
    if [[ $expected == overflow ]]; then status=1; fi
    for mode in baseline mixed; do
        rc=0
        "${runner[@]}" "$work/$mode" "$tag" "$offset" >"$work/$mode.out" 2>"$work/$mode.err" || rc=$?
        if [[ $rc != "$status" ]]; then
            echo "exit $rc in $mode for $tag $offset" >&2
            cat "$work/$mode.err" >&2
            exit 1
        fi
    done
    cmp "$work/baseline.out" "$work/mixed.out"
    cmp "$work/baseline.err" "$work/mixed.err"
    if [[ $status == 0 ]]; then
        printf '%s\n' "$expected" | cmp - "$work/baseline.out"
    else
        grep -q '^panic: integer overflow at .*mixed_tags[.]coil:' "$work/baseline.err"
        grep -q '^  in tag_width at .*mixed_tags[.]coil:' "$work/baseline.err"
        grep -q '^  in main at .*mixed_tags[.]coil:' "$work/baseline.err"
    fi
}

check_case 0 -7 -6,true,0
check_case 1 -7 -5,false,0
check_case 2 -7 -3,true,0
check_case 3 -7 1,false,-73
# The final addition must still identify the original MIR site.
check_case 0 9223372036854775806 9223372036854775807,true,0
check_case 3 9223372036854775800 overflow
echo "mixed Coil boxed enum tag projections passed"
