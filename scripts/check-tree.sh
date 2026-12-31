#!/usr/bin/env bash
# Compile the recursive enum example from the same Coil checkout as the selector.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
source_file=${COIL_LANG:-../coil-lang}/examples/tree.coil
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ ! -f $source_file ]]; then
    echo "Set COIL_LANG to the Coil checkout containing examples/tree.coil" >&2
    exit 1
fi
work=$(mktemp -d target/tree-XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" compile --auto-par off --fold-calls off --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    "$source_file" -o "$work/example.ccoil"
names=$("$selector" "$work/example.ccoil" --select sum_tree "$work/example.cnmir")
[[ $names == sum_tree ]]
host=$(uname -m)
for arch in x86_64 aarch64 riscv64; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize --unwind-tables); fi
        base="$work/$arch-$mode"
        "$emitter" "$arch" "$names" "$work/example.cnmir" --coil-unwind report_panic \
            "${flags[@]}" >"$base.o" 2>"$base.sites" || { cat "$base.sites" >&2; exit 1; }
        if [[ $arch == x86_64 && $mode == normal ]]; then
            python3 testing/tree.py "$source_file" "$emitter" "$work"
        else
            cmp "$work/x86_64-normal.sites" "$base.sites"
        fi
        if [[ $arch == "$host" ]]; then
            cc -O2 -Wall -Wextra -Werror tests/sum_tree.c "$base.o" -o "$base"
            "$base"
        elif [[ ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "$arch" "$base" tests/sum_tree.c "$base.o"
        else
            continue
        fi
        echo "$arch $mode recursive tree passed"
    done
done

# Use the actual runtime to allocate and release the tree. Resolve the
# private body by name since its label depends on the Coil checkout.
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    export LC_ALL=C
    "${COIL:-coil}" package --release --emit obj --auto-par off --fold-calls off \
        --root "${COIL_STDLIB:-../coil-stdlib/src}" "$source_file" -o "$work/program.o"
    id=$(python3 testing/runtime_symbols.py "$work/program.o" sum_tree)
    objcopy --globalize-symbol="$id" "$work/program.o" "$work/exposed.o"
    objcopy --weaken-symbol="$id" "$work/exposed.o" "$work/runtime.o"
    for mode in normal optimized; do
        cc "-DTREE_BODY=$id" tests/tree_bridge.S "$work/runtime.o" "$work/x86_64-$mode.o" \
            -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/mixed"
        "$work/mixed" > "$work/result"
        [[ $(cat "$work/result") == 6 ]]
        echo "$mode recursive traversal passed with Coil runtime objects"
    done
fi
