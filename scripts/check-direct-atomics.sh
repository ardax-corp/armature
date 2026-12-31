#!/usr/bin/env bash
# Direct typed callers are separate objects from the target atomic helpers.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-atomics.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/atomic.coil
roots=compare_word,increment_word,publish_word
archive="$work/atomic.ccoil"
"${COIL:-coil}" compile --allow-memory --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$archive"

reject() {
    local reason=$1
    shift
    if "$host" "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid atomic request: $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject 'requires --typed' "$archive" compare_word x86_64 --atomic-runtime
for mode in archive source; do
    input=("$archive")
    if [[ $mode == source ]]; then input=(--source --root "$stdlib" "$src"); fi
    reject --allow-memory "${input[@]}" "$roots" x86_64 --typed --atomic-runtime
    for root in compare_word increment_word; do
        reject --atomic-runtime "${input[@]}" "$root" x86_64 --typed --allow-memory
    done
done
grants=(--typed --atomic-runtime --allow-memory)
reject 'conflicts with import armature_cas64' "$archive" compare_word x86_64 armature_cas64 "${grants[@]}"
for root in compare_word increment_word; do
    symbol=armature_cas64
    if [[ $root == increment_word ]]; then symbol=armature_fetch_add64; fi
    "$host" "$archive" "$root" x86_64 "${grants[@]}" >"$work/single.o"
    test "$(nm -u "$work/single.o" | awk '{print $NF}')" = "$symbol"
done

check_debug() {
    LC_ALL=C python3 - "$1" "$2" <<'PYTHON'
import re
import subprocess
import sys

arch, obj = sys.argv[1:]
def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

lines = {int(r[2], 0): int(r[1]) for r in map(str.split, readelf("-wL").splitlines())
         if len(r) >= 3 and r[0].endswith("atomic.coil") and r[1].isdigit()}
cas, add = "armature_cas64", "armature_fetch_add64"
calls = [(r[4], lines[int(r[0], 16) - (arch == "x86_64")])
         for r in map(str.split, readelf("-Wr").splitlines())
         if len(r) >= 5 and r[4] in (cas, add)]
assert sorted(calls) == sorted([(cas, 7), (add, 12), (add, 17), (cas, 18)]), (arch, calls)
symbols = [(int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"]
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
assert len(symbols) == 3 and ranges == sorted((pc, pc + n) for pc, n in symbols), (arch, ranges, symbols)
PYTHON
}

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    profile=$arch
    if [[ $arch == riscv64* ]]; then profile=riscv64+a; fi
    target/armature-emit "$profile" --atomic-runtime >"$work/helpers.o"
    if [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
        mkdir -p "$ARMATURE_TYPED_FIXTURES"
        cp "$work/helpers.o" "$ARMATURE_TYPED_FIXTURES/$arch-atomic_helpers.o"
    fi
    for flags in 0 3; do
        options=("$roots" "$arch" "${grants[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$archive" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_atomics-$flags.o"
            fi
            continue
        fi
        if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o"; fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_atomics.c \
                "$work/out.o" "$work/helpers.o"
        fi
        if [[ $arch == x86_64 ]]; then
            scripts/run-linux-fixture.sh "$arch" "$work/threads" -pthread tests/atomics.c \
                "$work/out.o" "$work/helpers.o"
        fi
    done
    echo "$arch direct typed atomic calls passed"
done
