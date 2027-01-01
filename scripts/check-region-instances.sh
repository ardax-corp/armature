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

# Resolve the child against the same archive, but leave its definition
# out of the parent closure. Each object gets its own panic site table.
check_split_instances() {
    local fixture=$1 roots=$2 provider=$3 types=$4 host=$5
    shift 5
    local base="$work/$fixture-split" archive="$work/$fixture.ccoil"
    local reply lines child arch mode part names handler flags
    reply=$("$selector" --line-map "$base-parent.lines" "$archive" --closure \
        "$roots" "$base-parent.cnmir" "region:@$provider")
    mapfile -t lines <<< "$reply"
    [[ ${#lines[@]} == 2 && ${lines[0]} == "$roots" &&
       ${lines[1]%%,*} =~ ^[0-9]+$ && ${lines[1]#*,} == "$provider,$types" ]]
    child=$("$selector" --line-map "$base-child.lines" "$archive" --select \
        "$provider" "$base-child.cnmir")
    [[ $child == "$provider" ]]
    for arch in "${targets[@]}"; do
        for mode in normal optimized; do
            for part in parent child; do
                flags=()
                if [[ $mode == optimized ]]; then
                    flags+=(--optimize --unwind-tables --line-map "$base-$part.lines")
                fi
                if [[ $part == parent ]]; then
                    names=${lines[0]}
                    handler=product_bail
                    flags+=(--import-region "${lines[1]}")
                else
                    names=$child
                    handler=child_bail
                fi
                "$emitter" "$arch" "$names" "$base-$part.cnmir" --coil-unwind "$handler" \
                    --defer queue_cleanup "${flags[@]}" >"$base-$part.o" 2>"$base-$part-$mode.sites" || {
                        cat "$base-$part-$mode.sites" >&2
                        exit 1
                    }
            done
            scripts/run-linux-fixture.sh "$arch" "$work/run" -DSPLIT "$@" "$host" \
                "$base-parent.o" "$base-child.o" "$work/$arch-arena.o"
            echo "$arch $mode $fixture split region calls passed"
        done
        for part in parent child; do
            cmp "$base-$part-normal.sites" "$base-$part-optimized.sites"
        done
    done
}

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
# Invalid providers must be rejected before the selector publishes MIR.
for provider in held_value 'missing$region' 'child$region$words'; do
    if "$selector" "$work/calls.ccoil" --closure 'assemble$region' "$work/invalid.cnmir" \
        "region:@$provider" >"$work/reply" 2>"$work/error"; then
        echo "accepted invalid region provider $provider" >&2
        exit 1
    fi
    [[ ! -e "$work/invalid.cnmir" && ! -s "$work/reply" ]]
done
check_split_instances calls 'assemble$region,held_value' 'child$region' i64 tests/region_calls.c
check_split_instances branch 'assemble$region,held_value' 'child$region' i64 tests/region_calls.c -DBRANCH
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/region_mixed.coil -o "$work/mixed.ccoil"
check_split_instances mixed 'holder$region' 'item$region' i64,f64,bool tests/region_mixed.c
python3 -B testing/region_calls.py "$emitter" "$work"
