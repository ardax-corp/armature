#!/usr/bin/env bash
# Verify ordinary constructors routed by the host and a Coil region clone.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
work=$(mktemp -d target/region-instances.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    "$emitter" "$arch" --region-runtime >"$work/$arch-arena.o"
done

check_instances() {
    local source=$1 fixture=$2 selection=$3
    shift 3
    local names arch mode flags
    local host="tests/region_$fixture.c"
    local cflags=()
    if [[ $fixture == branch ]]; then host=tests/region_calls.c; cflags=(-DBRANCH); fi
    "${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
        "adapters/fixtures/$source.coil" -o "$work/$fixture.ccoil"
    names=$("$selector" --line-map "$work/$fixture-lines" "$work/$fixture.ccoil" --select \
        "$selection" "$work/$fixture.cnmir")
    [[ $names == "$selection" ]]
    if [[ $fixture == point ]]; then python3 -B testing/region_point.py "$emitter" "$work"; fi
    if [[ $fixture == nested ]]; then python3 -B testing/region_nested.py "$emitter" "$work"; fi
    for arch in "${targets[@]}"; do
        for mode in normal optimized; do
            flags=()
            if [[ $mode == optimized ]]; then flags+=(--optimize --unwind-tables --line-map "$work/$fixture-lines"); fi
            "$emitter" "$arch" "$names" "$work/$fixture.cnmir" --coil-unwind product_bail \
                "$@" "${flags[@]}" >"$work/test.o" 2>"$work/$mode-sites" || {
                    cat "$work/$mode-sites" >&2
                    exit 1
                }
            scripts/run-linux-fixture.sh "$arch" "$work/run" "${cflags[@]}" "$host" \
                "$work/test.o" "$work/$arch-arena.o"
            echo "$arch $mode $fixture $selection passed"
        done
        cmp "$work/normal-sites" "$work/optimized-sites"
    done
}
check_instances construct instances sample,pair,record,optional_x
check_instances region_point point 'point$region,point_value' --defer queue_cleanup
check_instances region_held held hold,held_value
check_instances region_nested nested 'hold_local$region,held_value' --defer queue_cleanup
check_instances region_deep deep 'build$region,visit' --defer queue_cleanup
check_instances region_calls calls 'assemble$region,child$region,held_value' --defer queue_cleanup
check_instances region_branch branch 'assemble$region,child$region,held_value' --defer queue_cleanup
python3 -B testing/region_calls.py "$emitter" "$work"
