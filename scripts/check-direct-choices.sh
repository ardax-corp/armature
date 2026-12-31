#!/usr/bin/env bash
# Test named Coil function values and branch- and loop-selected callbacks.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-choices.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
src=adapters/fixtures/choices.coil
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
archive="$work/input.ccoil"
frontend=(--root "$stdlib" --auto-par off --fold-calls off "$src")
"$coil" compile "${frontend[@]}" -o "$archive"

# The host selects pick_word, bump and decrease through named_choice.
roots=named_choice,pick_loop
dispatch=(invoke_choice i64,i64,i64)
bump=(--function @bump 11 "${dispatch[@]}")
decrease=(--function @decrease 22 "${dispatch[@]}")
branch=(--callback pick_word 1 "${dispatch[@]}" --callback pick_word 2 "${dispatch[@]}")
loop=(--callback pick_loop 1 "${dispatch[@]}" --callback pick_loop 2 "${dispatch[@]}")
receivers=("${branch[@]}" "${loop[@]}")

check_debug() {
    LC_ALL=C python3 - "$1" "$2" <<'PYTHON'
import subprocess
import sys

arch, obj = sys.argv[1:]
def rows(option):
    return [s.split() for s in subprocess.check_output(["readelf", option, obj], text=True).splitlines()]

# A callback handle is a literal. Only the dispatcher needs an import.
undefined = {r[7] for r in rows("-Ws") if len(r) == 8 and r[6] == "UND"}
assert undefined == {"invoke_choice"}, (arch, undefined)
lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
         if len(r) >= 3 and r[0].endswith("choices.coil") and r[1].isdigit()}
calls = [(r[4], lines[int(r[0], 16) - (arch == "x86_64")])
         for r in rows("-Wr") if len(r) >= 5 and r[4] in ("invoke_choice", "pick_word")]
assert sorted(calls) == [("invoke_choice", 20), ("invoke_choice", 29), ("pick_word", 42)], (arch, calls)
PYTHON
}

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        common=("$roots" "$arch" --typed)
        if [[ $flags == 3 ]]; then common+=(--optimize --unwind-tables --debug-lines); fi
        options=("${common[@]}" "${bump[@]}" "${decrease[@]}" "${receivers[@]}")
        "$host" "$archive" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_choices-$flags.o"
            fi
            continue
        fi
        if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o"; fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_choices.c "$work/out.o"
            # Choose two named tokens whose low words are identical.
            "$host" "$archive" "${common[@]}" "${receivers[@]}" \
                --function @bump 4294967307 "${dispatch[@]}" \
                --function @decrease -9223372036854775797 "${dispatch[@]}" >"$work/wide.o"
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/wide" -DWIDE_HANDLES \
                tests/typed_direct_choices.c "$work/wide.o"
        fi
        if [[ $arch == x86_64 && $flags == 3 ]]; then
            cc -std=c11 -O2 -Wall -Wextra -Werror -DCHOICES_MAIN tests/choices.c "$work/out.o" -o "$work/choices"
            "$work/choices" >"$work/direct.txt"
            for engine in native wasm; do
                "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                cmp "$work/direct.txt" "$work/$engine.txt"
            done
        fi
    done
    echo "$arch direct typed callback choices passed"
done

reject() {
    local reason=$1
    shift
    if "$host" "$archive" "$roots" x86_64 --typed "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid callback choice: $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
functions=("${bump[@]}" "${decrease[@]}")
reject 'unbound function target' "${receivers[@]}" "${bump[@]}"
reject 'unknown function target' "${receivers[@]}" "${functions[@]}" --function @missing 33 "${dispatch[@]}"
reject 'unused function target' "${receivers[@]}" "${functions[@]}" --function @named_choice 33 "${dispatch[@]}"
reject 'invalid function handle' "${receivers[@]}" "${bump[@]}" --function @decrease 9223372036854775808 "${dispatch[@]}"
reject 'duplicate function target' "${receivers[@]}" "${functions[@]}" --function @bump 33 "${dispatch[@]}"
reject 'duplicate function handle' "${receivers[@]}" "${bump[@]}" --function @decrease 11 "${dispatch[@]}"
reject 'leading i64' "${receivers[@]}" "${bump[@]}" --function @decrease 22 invoke_choice i64,f64,i64
reject 'function signature mismatch' "${receivers[@]}" "${bump[@]}" --function @decrease 22 wrong bool,i64,i64
# Leave out one source of a branch choice, then one source of a loop phi.
reject 'unbound callback' "${functions[@]}" "${loop[@]}" --callback pick_word 2 "${dispatch[@]}"
reject 'unbound callback' "${functions[@]}" "${branch[@]}" --callback pick_loop 1 "${dispatch[@]}"
reject 'conflicting callback' "${functions[@]}" "${branch[@]}" --callback pick_loop 1 "${dispatch[@]}" --callback pick_loop 2 other i64,i64,i64
