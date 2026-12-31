#!/usr/bin/env bash
# Branching and forwarding factories share a dispatcher with seven targets.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-factory-choices.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/factory.coil
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$work/input.ccoil"
"$coil" compile "${frontend[@]}" --memory none -o "$work/uncounted.ccoil"
callers=()
for factory in pick_op joined configured preset; do
    callers+=(--factory "$factory" invoke_choice i64,i64,i64)
done
bindings=("${callers[@]}" --factory nested invoke_choice i64,i64,i64)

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
expected = [("nested", 73), ("nested", 75), ("configured", 82),
            ("pick_op", 87), ("joined", 88), ("preset", 89)] + [("invoke_choice", 90)] * 3
lambdas = [name for name in symbols if "::<lambda@" in name]
assert len(lambdas) == 7 and "invoke_choice" in symbols, symbols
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
        options=(run_choice "$arch" --typed --allow-memory "${bindings[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$work/input.ccoil" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        "$host" "$work/uncounted.ccoil" "${options[@]}" >"$work/uncounted.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_factory_choices-$flags.o"
            fi
            continue
        fi
        for obj in "$work/out.o" "$work/uncounted.o"; do
            test -z "$(nm -u "$obj")"
            if [[ $flags == 3 ]]; then check_debug "$arch" "$obj"; fi
            if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_factory_choices.c "$obj"
            fi
        done
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            cc -O2 -Wall -Wextra -Werror -DPRINT_CHOICES tests/typed_direct_factory_choices.c "$work/out.o" -o "$work/reference"
            "$work/reference" >"$work/direct.txt"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                # main prints combine, rolling and run_choice for each n.
                awk 'NR % 3 == 0' "$work/$engine.txt" >"$work/choices.txt"
                cmp "$work/direct.txt" "$work/choices.txt"
            done
        fi
    done
    echo "$arch direct typed factory choices passed"
done

# A forwarded handle needs a known buffer size and a shared tag namespace.
reject() {
    local error=$1
    shift
    if "$host" "$work/input.ccoil" run_choice x86_64 --typed --allow-memory "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "Unexpectedly accepted $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$error" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject "unbound forwarded factory" "${callers[@]}"
reject "forwarded factories require the same dispatcher" "${callers[@]}" \
    --factory nested invoke_other i64,i64,i64
