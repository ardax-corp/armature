#!/usr/bin/env bash
# Build the recursive constructor and its reader together, then exercise
# every allocation failure against the same source sites on each target.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
source_file=${COIL_LANG:-../coil-lang}/examples/perf/enum_payload_walk.coil
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ ! -f $source_file ]]; then
    echo "Set COIL_LANG to the Coil checkout containing examples/perf/enum_payload_walk.coil" >&2
    exit 1
fi
work=$(mktemp -d target/expression-trees-XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
selection=build,eval
host=$(uname -m)
"${COIL:-coil}" compile --auto-par off --fold-calls off --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    "$source_file" -o "$work/example.ccoil"
names=$("$selector" --line-map "$work/lines" "$work/example.ccoil" --select "$selection" "$work/example.cnmir")
[[ $names == "$selection" ]]
check_object() {
    local arch=$1 mode=$2 input=$3
    local base="$work/$arch-$mode"
    local flags=() defines=()
    case $mode in
        optimized) flags+=(--optimize --unwind-tables --line-map "$work/lines") ;;
        overflow-*) flags+=(--optimize); defines+=("-DFAIL_ARGUMENT=${mode#overflow-}") ;;
    esac
    "$emitter" "$arch" "$names" "$input" --coil-unwind report_panic \
        --defer queue_cleanup "${flags[@]}" >"$base.o" 2>"$base.sites" || {
            cat "$base.sites" >&2
            exit 1
        }
    if [[ $arch == x86_64 && $mode == normal ]]; then
        python3 testing/expression_trees.py "$source_file" "$emitter" "$work"
    else
        cmp "$work/x86_64-normal.sites" "$base.sites"
    fi
    if [[ $arch == "$host" ]]; then
        cc -O2 -Wall -Wextra -Werror "${defines[@]}" tests/expression_trees.c "$base.o" -o "$base"
        "$base"
    elif [[ $cross == --cross ]]; then
        scripts/run-linux-fixture.sh "$arch" "$base" "${defines[@]}" tests/expression_trees.c "$base.o"
    else
        return
    fi
    echo "$arch $mode $selection passed"
}

cross=${1:-}
for arch in x86_64 aarch64 riscv64; do
    check_object "$arch" normal "$work/example.cnmir"
    check_object "$arch" optimized "$work/example.cnmir"
    for arg in 1 2 3; do
        check_object "$arch" "overflow-$arg" "$work/overflow-$arg.cnmir"
    done
done
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    scripts/check-expression-runtime.sh "$work/x86_64-normal.o" "$work/x86_64-optimized.o"
fi
