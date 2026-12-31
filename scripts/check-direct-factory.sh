#!/usr/bin/env bash
# Two factory results coexist and share a dispatcher.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-factory.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/factory.coil
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$work/input.ccoil"

bindings=(--factory adder invoke_factory i64,i64,i64 --factory adjust invoke_factory i64,i64,i64)

check_debug() {
    LC_ALL=C python3 - "$1" "$2" <<'PYTHON'
import re
import subprocess
import sys
from collections import Counter

arch, obj = sys.argv[1:]
def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

symbols = {r[7]: (int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"}
lines = {int(r[2], 0): int(r[1]) for r in map(str.split, readelf("-wL").splitlines())
         if len(r) >= 3 and r[0].endswith("factory.coil") and r[1].isdigit()}
expected = [("adder", 19), ("adjust", 20)] + [("invoke_factory", 21)] * 3
lambdas = [name for name in symbols if "::<lambda@" in name]
assert len(lambdas) == 2 and "invoke_factory" in symbols, symbols
expected.extend((name, lines[symbols[name][0]]) for name in lambdas)
calls = [(r[4], lines[int(r[0], 16) - (arch == "x86_64")])
         for r in map(str.split, readelf("-Wr").splitlines())
         if len(r) >= 5 and r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"}]
assert Counter(calls) == Counter(expected), (arch, calls, expected)
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
assert ranges == sorted((pc, pc + n) for pc, n in symbols.values()), (arch, ranges, symbols)
PYTHON
}

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=(combine "$arch" --typed --allow-memory "${bindings[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$work/input.ccoil" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_factory-$flags.o"
            fi
            continue
        fi
        test -z "$(nm -u "$work/out.o")"
        if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o"; fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_factory.c "$work/out.o"
        fi
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            cc -O2 -Wall -Wextra -Werror -DPRINT_COMBINE tests/typed_direct_factory.c "$work/out.o" -o "$work/reference"
            "$work/reference" >"$work/direct.txt"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                # main prints combine, rolling and run_choice for each n.
                awk 'NR % 3 == 1' "$work/$engine.txt" >"$work/combined.txt"
                cmp "$work/direct.txt" "$work/combined.txt"
            done
        fi
    done
    echo "$arch direct typed closure factories passed"
done

reject() {
    local error=$1
    shift
    if "$host" "$work/input.ccoil" combine x86_64 "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "Unexpectedly accepted $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$error" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject "requires --typed" "${bindings[@]}"
reject "requires --allow-memory" --typed "${bindings[@]}"
reject "duplicate factory" --typed --allow-memory "${bindings[@]}" "${bindings[@]}"
reject "unknown factory target" --typed --allow-memory "${bindings[@]}" --factory missing invoke_factory i64,i64,i64
reject "capture signature mismatch" --typed --allow-memory --factory adder invoke_factory i64,i64,bool \
    --factory adjust invoke_factory i64,i64,bool

# A single target omits the tag. Each call must still get distinct storage.
cat >"$work/repeat.coil" <<'COIL'
use io::sync::println;
#[inline(never)]
fn shift(int k) -> fn(int x) -> int {
    return fn (int x) use (k) => x + k;
}
#[inline(never)]
fn twice(int n) -> int {
    let first = shift(n);
    let second = shift(4);
    return first(second(first(2)));
}
fn main() { println(twice(9).show())?; }
COIL
cat >"$work/repeat.c" <<'C'
extern long twice(long);
extern long shift(long, long *);
extern long invoke_shift(long, long);
int main(void) {
    long record[3] = {1, 0, 2};
    long handle = shift(5, &record[1]);
    if (handle != (long)&record[1] || invoke_shift(handle, 3) != 8) return 1;
    if (record[0] != 1 || record[2] != 2) return 2;
    return twice(9) != 24 || twice(-3) != 0;
}
C
for mode in rc none; do
    "$coil" compile --root "$stdlib" --memory "$mode" --auto-par off --fold-calls off \
        "$work/repeat.coil" -o "$work/repeat.ccoil"
    "$host" "$work/repeat.ccoil" twice x86_64 --typed --allow-memory --factory shift invoke_shift i64,i64,i64 \
        --optimize --debug-lines --unwind-tables >"$work/repeat.o"
    cc -O2 -Wall -Wextra -Werror "$work/repeat.c" "$work/repeat.o" -o "$work/repeat"
    "$work/repeat"
done
