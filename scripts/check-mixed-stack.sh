#!/usr/bin/env bash
# A stack bail in a retained call must skip every pending continuation.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-stack.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_stack.coil)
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

for mode in baseline mixed; do
    unset COIL_ARMATURE_LEAVES COIL_ARMATURE_TAILS COIL_ARMATURE_BLOCKS
    if [[ $mode == mixed ]]; then export COIL_ARMATURE_LEAVES=stack_step; fi
    exe="$work/$mode"
    "$compiler" "${options[@]}" -o "$exe" 2>"$exe.log" || { cat "$exe.log" >&2; exit 1; }
    cat "$exe.log" >&2
    if [[ $mode == mixed ]]; then
        grep -Fq 'armature: continuation stack_step (' "$exe.log"
        grep -Fq 'armature: defined stack_step (' "$exe.log"
    elif grep -q '^armature: defined ' "$exe.log"; then exit 1; fi

    # After 42 descents the 43 private +1 and 42 native +2 operations
    # must all run. Exhaustion instead has to reach main without a result.
    "${runner[@]}" "$exe" 42 >"$exe.out" 2>"$exe.err"
    printf '127\n' | cmp - "$exe.out"
    test ! -s "$exe.err"
    rc=0
    timeout 30 "${runner[@]}" "$exe" 100000000 >"$exe.out" 2>"$exe.err" || rc=$?
    if [[ $rc != 1 || -s $exe.out ]]; then
        echo "$mode: expected stack panic without output, got exit $rc" >&2
        head "$exe.err" >&2
        exit 1
    fi
    grep -q '^panic: stack overflow: recursion exceeds the stack limit' "$exe.err"
done

# Stack layout can change which of the two calls runs out of space first.
# Check the reported site against the top frame and compare both call sites
# without assuming the same depth, parity or backtrace truncation limit.
for mode in baseline mixed; do
    awk '
        NR == 1 { sub(/^panic: stack overflow: recursion exceeds the stack limit at /, ""); site = $0; next }
        NR == 2 && $4 != site { exit 1 }
        /^  in stack_(step|descend) at .*mixed_stack[.]coil:[0-9]+:[0-9]+$/ {
            if ($2 == last || ($2 in seen && seen[$2] != $0)) exit 1
            last = $2
            seen[last] = $0
            next
        }
        { exit 1 }
        END {
            if (NR < 5 || length(seen) != 2) exit 1
            print seen["stack_step"]
            print seen["stack_descend"]
        }
    ' "$work/$mode.err" >"$work/$mode.sites"
done
cmp "$work/baseline.sites" "$work/mixed.sites"
echo "mixed Coil recursive stack panic passed"
