#!/usr/bin/env bash
# Build the recursive constructor and its reader together, then exercise
# every allocation failure against the same source sites on each target.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
source_file=${COIL_LANG:-../coil-lang}/examples/perf/binary_trees.coil
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ ! -f $source_file ]]; then
    echo "Set COIL_LANG to the Coil checkout containing examples/perf/binary_trees.coil" >&2
    exit 1
fi
root=$(mktemp -d target/binary-trees-XXXXXXXX)
trap 'rm -rf -- "$root"' EXIT
host=$(uname -m)
check_constructor() {
    local source=$1 selection=$2
    shift 2
    local names arch mode flags base helpers
    local work="$root/$selection"
    local fixture=tests/binary_trees.c
    if [[ $selection == "$region" ]]; then fixture=tests/region_trees.c; fi
    mkdir "$work"
    "${COIL:-coil}" compile --auto-par off --fold-calls off --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        "$source" -o "$work/example.ccoil"
    names=$("$selector" --line-map "$work/lines" "$work/example.ccoil" --select "$selection" "$work/example.cnmir")
    [[ $names == "$selection" ]]
    for arch in x86_64 aarch64 riscv64; do
        helpers=()
        if [[ $selection == "$region" ]]; then
            "$emitter" "$arch" --region-runtime >"$work/$arch-arena.o"
            helpers+=("$work/$arch-arena.o")
            if [[ $arch == "$host" ]]; then
                cc -O2 -Wall -Wextra -Werror tests/region_allocator.c "${helpers[@]}" -o "$work/$arch-allocator"
                "$work/$arch-allocator"
            elif [[ $cross == --cross ]]; then
                scripts/run-linux-fixture.sh "$arch" "$work/$arch-allocator" tests/region_allocator.c "${helpers[@]}"
            fi
        fi
        for mode in normal optimized; do
            flags=()
            if [[ $mode == optimized ]]; then flags+=(--optimize --unwind-tables --line-map "$work/lines"); fi
            base="$work/$arch-$mode"
            "$emitter" "$arch" "$names" "$work/example.cnmir" --coil-unwind report_panic \
                --defer queue_cleanup "${flags[@]}" >"$base.o" 2>"$base.sites" || {
                    cat "$base.sites" >&2
                    exit 1
                }
            if [[ $arch == x86_64 && $mode == normal ]]; then
                if [[ $selection == "$region" ]]; then
                    python3 -B testing/region_trees.py "$source" "$emitter" "$work"
                elif [[ $selection == "$split" ]]; then
                    python3 testing/tree_words.py "$source" "$emitter" "$work"
                elif [[ $selection == bottom_up,item_check ]]; then
                    python3 testing/binary_trees.py "$source" "$emitter" "$work"
                fi
            else
                cmp "$work/x86_64-normal.sites" "$base.sites"
            fi
            if [[ $arch == "$host" ]]; then
                cc -O2 -Wall -Wextra -Werror "$@" "$fixture" "$base.o" "${helpers[@]}" -o "$base"
                "$base"
            elif [[ $cross == --cross ]]; then
                scripts/run-linux-fixture.sh "$arch" "$base" "$@" "$fixture" "$base.o" "${helpers[@]}"
            else
                continue
            fi
            echo "$arch $mode $selection passed"
        done
    done
}

cross=${1:-}
region='bottom_up$region,item_check,item_check$words,bottom_up$region$words'
split='bottom_up,item_check,item_check$words,bottom_up$words'
check_constructor "$source_file" bottom_up,item_check
check_constructor "$source_file" "$split" -DREAD_WORDS -DBUILD_WORDS
check_constructor "$source_file" "$region"
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    # Exercise forward references as well as both allocation strategies
    # under the original driver. The word twins precede the boxed bodies.
    group='bottom_up$region$words,bottom_up$words,item_check$words,item_check,bottom_up,bottom_up$region'
    "$selector" --line-map "$root/lines" "$root/$region/example.ccoil" --select "$group" "$root/group.cnmir" >/dev/null
    "$emitter" x86_64 "$group" "$root/group.cnmir" --coil-unwind report_panic \
        --defer queue_cleanup --line-map "$root/lines" --unwind-tables --optimize \
        >"$root/group.o" 2>"$root/group.sites" || { cat "$root/group.sites" >&2; exit 1; }
    scripts/check-expression-runtime.sh --region-words "$root/group.o"
    scripts/check-expression-runtime.sh --build-words "$root/$split/x86_64-normal.o" "$root/$split/x86_64-optimized.o"
    scripts/check-expression-runtime.sh --tree-words "$root/$split/x86_64-normal.o" "$root/$split/x86_64-optimized.o"
    scripts/check-binary-runtime.sh "$root/bottom_up,item_check/x86_64-normal.o" "$root/bottom_up,item_check/x86_64-optimized.o"
fi
check_constructor adapters/fixtures/wide_tree.coil grow -DWIDE_TREE
check_constructor adapters/fixtures/wide_words.coil 'grow,grow$words' -DWIDE_TREE -DBUILD_WORDS
