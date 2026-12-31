#!/usr/bin/env bash
# A new factory result must leave the previous closure alive until its last use.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-rolling.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/factory.coil
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$work/input.ccoil"
"$coil" compile "${frontend[@]}" --memory none -o "$work/uncounted.ccoil"
bindings=(--factory adder invoke_roll i64,i64,i64)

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
expected = [("adder", 26), ("adder", 30), ("invoke_roll", 31)]
lambdas = [name for name in symbols if "::<lambda@" in name]
assert len(lambdas) == 1 and "invoke_roll" in symbols, symbols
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
        options=(rolling "$arch" --typed --allow-memory "${bindings[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$work/input.ccoil" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        "$host" "$work/uncounted.ccoil" "${options[@]}" >"$work/uncounted.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_rolling-$flags.o"
            fi
            continue
        fi
        for obj in "$work/out.o" "$work/uncounted.o"; do
            test -z "$(nm -u "$obj")"
            if [[ $flags == 3 ]]; then check_debug "$arch" "$obj"; fi
            if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_rolling.c "$obj"
            fi
        done
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            cc -O2 -Wall -Wextra -Werror -DPRINT_ROLLING tests/typed_direct_rolling.c "$work/out.o" -o "$work/reference"
            # A word allocated per iteration would exceed this stack budget.
            (ulimit -s 256; "$work/reference") >"$work/direct.txt"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                # main prints combine, rolling and run_choice for each n.
                awk 'NR % 3 == 2' "$work/$engine.txt" >"$work/rolling.txt"
                cmp "$work/direct.txt" "$work/rolling.txt"
            done
        fi
    done
    echo "$arch direct typed rolling factory passed"
done

# The loop closure is larger than the initial one. The second function
# also keeps two references to the seed through the first iteration.
for mode in rc none; do
    "$coil" compile --root "$stdlib" --auto-par off --fold-calls off --memory "$mode" \
        adapters/fixtures/rolling.coil -o "$work/$mode.ccoil"
done
shared=(--factory seed invoke_step i64,i64,i64 --factory step invoke_step i64,i64,i64)
if "$host" "$work/rc.ccoil" mixed x86_64 --typed --allow-memory \
    --factory seed invoke_seed i64,i64,i64 --factory step invoke_step i64,i64,i64 \
    >"$work/bad.o" 2>"$work/error"; then
    echo "accepted different dispatchers in one closure history" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -Fq 'loop factories require the same dispatcher' "$work/error"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=(mixed,delayed "$arch" --typed --allow-memory "${shared[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        for mode in rc none; do
            "$host" "$work/$mode.ccoil" "${options[@]}" >"$work/sizes.o"
            if [[ $arch == *-* ]]; then
                if [[ $mode == rc && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    cp "$work/sizes.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_rolling_sizes-$flags.o"
                fi
            elif [[ $arch == x86_64 || ${1:-} == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_rolling_sizes.c "$work/sizes.o"
            fi
        done
    done
    echo "$arch mixed-size and two-step factory histories passed"
done
