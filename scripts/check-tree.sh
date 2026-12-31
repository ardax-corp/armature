#!/usr/bin/env bash
# Compile just the evaluator. Keep tree construction, ownership and the
# benchmark driver in the original Coil program for the mixed link.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
example=tree.coil
body=sum_tree
fixture=tree
if [[ ${1:-} == --eval ]]; then
    shift
    example=perf/enum_payload_walk.coil
    body=eval
    fixture=eval
fi
source_file=${COIL_LANG:-../coil-lang}/examples/$example
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ ! -f $source_file ]]; then
    echo "Set COIL_LANG to the Coil checkout containing examples/$example" >&2
    exit 1
fi
work=$(mktemp -d target/$fixture-XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
args=(--auto-par off --fold-calls off --root "${COIL_STDLIB:-../coil-stdlib/src}" "$source_file")
"${COIL:-coil}" compile "${args[@]}" -o "$work/example.ccoil"
names=$("$selector" --line-map "$work/lines" "$work/example.ccoil" --select "$body" "$work/example.cnmir")
[[ $names == "$body" ]]
host=$(uname -m)
for arch in x86_64 aarch64 riscv64; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize --unwind-tables --line-map "$work/lines"); fi
        base="$work/$arch-$mode"
        "$emitter" "$arch" "$names" "$work/example.cnmir" --coil-unwind report_panic \
            "${flags[@]}" >"$base.o" 2>"$base.sites" || { cat "$base.sites" >&2; exit 1; }
        if [[ $arch == x86_64 && $mode == normal ]]; then
            python3 "testing/$fixture.py" "$source_file" "$emitter" "$work"
        else
            cmp "$work/x86_64-normal.sites" "$base.sites"
        fi
        if [[ $mode == optimized && $body == eval ]]; then
            python3 testing/eval.py "$source_file" --debug "$base.o" "$arch"
        fi
        if [[ $arch == "$host" ]]; then
            cc -O2 -Wall -Wextra -Werror "tests/$body.c" "$base.o" -o "$base"
            "$base"
        elif [[ ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "$arch" "$base" "tests/$body.c" "$base.o"
        else
            continue
        fi
        echo "$arch $mode $body passed"
    done
done

# Run the full workload only on the host. Reuse the native package for
# both substitutions so only the implementation of the traversal differs.
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    export LC_ALL=C
    "${COIL:-coil}" package --release --emit obj "${args[@]}" -o "$work/program.o"
    libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
    cc "$work/program.o" "${libs[@]}" -o "$work/native"
    timeout 60 "$work/native" > "$work/checksum"
    if [[ $body == sum_tree ]]; then
        [[ $(cat "$work/checksum") == 6 ]]
    fi
    grep -Eq '^-?[0-9]+$' "$work/checksum"
    id=$(python3 testing/runtime_symbols.py "$work/program.o" "$body")
    objcopy --globalize-symbol="$id" "$work/program.o" "$work/exposed.o"
    objcopy --weaken-symbol="$id" "$work/exposed.o" "$work/runtime.o"
    for mode in normal optimized; do
        cc "-DTREE_BODY=$id" "-DTRAVERSAL=$body" tests/tree_bridge.S "$work/runtime.o" "$work/x86_64-$mode.o" \
            "${libs[@]}" -o "$work/mixed"
        timeout 60 "$work/mixed" > "$work/result"
        diff -u "$work/checksum" "$work/result"
        echo "$mode mixed $body matched the native checksum $(cat "$work/checksum")"
    done
fi
