#!/usr/bin/env bash
# A new snapshot must not overwrite an older, still-live closure.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-carried.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/carried.coil
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$work/input.ccoil"

bindings=(--callback consume 0 invoke_old i64,i64,i64)
for function in carried lag run_carried run_lag; do
    bindings+=(--capture-in "$function" invoke_old i64,i64,i64)
done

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
         if len(r) >= 3 and r[0].endswith("carried.coil") and r[1].isdigit()}
expected = [("invoke_old", 5), ("consume", 15), ("consume", 30), ("lag", 40), ("carried", 45)]
# Dispatch to four distinct nested functions, each with its own entry line.
lambdas = [name for name in symbols if "::<lambda@" in name]
assert len(lambdas) == 4 and "invoke_old" in symbols, symbols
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
        options=(run_carried,run_lag "$arch" --typed --allow-memory "${bindings[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$work/input.ccoil" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_carried-$flags.o"
            fi
            continue
        fi
        test -z "$(nm -u "$work/out.o")"
        if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o"; fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_carried.c "$work/out.o"
        fi
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            cc -O2 -Wall -Wextra -Werror -DCARRIED_MAIN tests/carried.c "$work/out.o" -o "$work/reference"
            "$work/reference" >"$work/direct.txt"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                cmp "$work/direct.txt" "$work/$engine.txt"
            done
        fi
    done
    echo "$arch direct typed loop-carried captures passed"
done

# Exercise a longer history both with and without counted cleanup.
sed -e '/let second = start;/a\
    let third = start;' -e 's/second = next;/second = third; third = next;/' "$src" >"$work/deeper.coil"
for mode in rc none; do
    "$coil" compile --root "$stdlib" --auto-par off --fold-calls off --memory "$mode" \
        "$work/deeper.coil" -o "$work/deeper.ccoil"
    "$host" "$work/deeper.ccoil" run_carried,run_lag x86_64 --typed --allow-memory \
        --optimize --debug-lines --unwind-tables "${bindings[@]}" >"$work/deeper.o"
    cc -O2 -Wall -Wextra -Werror -DLAG=3 tests/typed_direct_carried.c "$work/deeper.o" -o "$work/deeper"
    "$work/deeper"
done
