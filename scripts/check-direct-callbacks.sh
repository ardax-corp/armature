#!/usr/bin/env bash
# Dispatch borrowed Coil callbacks through C providers, including two
# layers of argument forwarding with different parameter orders.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-callbacks.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
src=adapters/fixtures/callbacks.coil
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
archive="$work/input.ccoil"
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$archive"

# The host selects relay_word, compose_word and choose_amount transitively.
# The implementations called back from C must be selected explicitly.
roots=chain_word,relay_amount,bump,positive,scale
word=(--callback compose_word 0 apply_word i64,i64,i64)
test_word=(--callback choose_amount 1 test_word bool,i64,i64)
amount=(--callback choose_amount 2 apply_amount f64,i64,f64,i64)
bindings=("${word[@]}" "${test_word[@]}" "${amount[@]}")

check_debug() {
    LC_ALL=C python3 - "$1" "$2" <<'PYTHON'
import re
import subprocess
import sys
from collections import Counter

arch, obj = sys.argv[1:]
def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

lines = {int(r[2], 0): int(r[1]) for r in map(str.split, readelf("-wL").splitlines())
         if len(r) >= 3 and r[0].endswith("callbacks.coil") and r[1].isdigit()}
expected = Counter({("apply_word", 20): 2, ("test_word", 30): 1, ("apply_amount", 31): 1,
                    ("compose_word", 38): 1, ("choose_amount", 43): 1, ("relay_word", 48): 1})
calls = Counter((r[4], lines[int(r[0], 16) - (arch == "x86_64")])
                for r in map(str.split, readelf("-Wr").splitlines())
                if len(r) >= 5 and r[4] in {name for name, line in expected})
assert calls == expected, (arch, calls)
symbols = [(int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"]
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
assert len(symbols) == 8 and ranges == sorted((pc, pc + n) for pc, n in symbols), (arch, ranges, symbols)
PYTHON
}

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=("$roots" "$arch" --typed "${bindings[@]}")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$archive" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_callbacks-$flags.o"
            fi
            continue
        fi
        if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o"; fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_callbacks.c "$work/out.o"
        fi
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            # A matching assertion on a forwarding-only parameter must not
            # add a second import or change the code.
            "$host" "$archive" "${options[@]}" --callback relay_word 1 apply_word i64,i64,i64 >"$work/relay.o"
            cmp "$work/out.o" "$work/relay.o"
            cc -std=c11 -O2 -Wall -Wextra -Werror -DDISPATCH_MAIN tests/dispatch.c "$work/out.o" -o "$work/dispatch"
            "$work/dispatch" >"$work/direct.txt"
            cc -std=c11 -O2 -Wall -Wextra -Werror tests/direct_callback_unwind.c "$work/out.o" -o "$work/unwind"
            "$work/unwind"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                cmp "$work/direct.txt" "$work/$engine.txt"
            done
        fi
    done
    echo "$arch direct typed callback dispatch passed"
done

reject() {
    local reason=$1
    shift
    if "$host" "$archive" "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid callback request: $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
compose=(compose_word x86_64 --typed)
reject 'requires --typed' compose_word x86_64 "${word[@]}"
reject 'explicit handle hooks' "${compose[@]}"
reject 'unbound callback' "$roots" x86_64 --typed "${word[@]}" "${test_word[@]}"
reject 'duplicate callback' "${compose[@]}" "${word[@]}" "${word[@]}"
reject 'unused callback' "${compose[@]}" "${word[@]}" --callback compose_word 1 other i64,i64,i64
reject 'invalid callback index' "${compose[@]}" --callback compose_word -1 apply_word i64,i64,i64
reject 'invalid callback signature type' "${compose[@]}" --callback compose_word 0 apply_word i64,i64,ptr
reject 'leading i64' "${compose[@]}" --callback compose_word 0 apply_word i64,f64,i64
reject 'callback signature' "${compose[@]}" --callback compose_word 0 apply_word bool,i64,i64
reject 'callback signature' "${compose[@]}" --callback compose_word 0 apply_word i64,i64,f64
reject 'callback signature' "${compose[@]}" --callback compose_word 0 apply_word i64,i64
reject 'conflicting callback signatures' "$roots" x86_64 --typed "${word[@]}" --callback choose_amount 1 apply_word bool,i64,i64
reject 'conflicting callback' "$roots" x86_64 --typed "${bindings[@]}" --callback relay_word 1 other i64,i64,i64
reject 'conflicts with import' "${compose[@]}" --callback compose_word 0 compose_word i64,i64,i64
reject 'managed handle hooks' "${compose[@]}" "${word[@]}" --release drop
