#!/usr/bin/env bash
# Feed generated class constructors and a borrowed reader to the same arena.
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
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/construct.coil -o "$work/construct.ccoil"
names=$("$selector" --line-map "$work/lines" "$work/construct.ccoil" --select \
    sample,pair,record,optional_x "$work/construct.cnmir")
for arch in "${targets[@]}"; do
    "$emitter" "$arch" --region-runtime >"$work/arena.o"
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize --unwind-tables --line-map "$work/lines"); fi
        "$emitter" "$arch" "$names" "$work/construct.cnmir" --coil-unwind product_bail \
            "${flags[@]}" >"$work/construct.o" 2>"$work/$mode-sites" || {
                cat "$work/$mode-sites" >&2
                exit 1
            }
        scripts/run-linux-fixture.sh "$arch" "$work/instances" tests/region_instances.c \
            "$work/construct.o" "$work/arena.o"
        echo "$arch $mode region instances passed"
    done
    cmp "$work/normal-sites" "$work/optimized-sites"
done
