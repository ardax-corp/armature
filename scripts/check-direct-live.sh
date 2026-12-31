#!/usr/bin/env bash
# Owned rows survive one or more scalar calls, including a join of two borrows.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-live.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/direct_live.coil
cross=${1:-}
roots=live_at,live_twice,live_join
row_hooks=(--typed --array-len test_length --array-borrow test_borrow --retain-return test_retain
           --release test_release)
hooks=("${row_hooks[@]}" --share-row test_share --array-read test_read)

check_exceptions() {
    local flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer)
    c++ "${flags[@]}" tests/direct_live_unwind.cpp "$work/checked.o" -o "$work/throw"
    "$work/throw"

    "$host" "$work/input.ccoil" "$roots" x86_64 report "${row_hooks[@]}" \
        --try-share-row try_share --try-row-len try_length --try-row-read try_read \
        --optimize --debug-lines --unwind-tables >"$work/try.o"
    c++ "${flags[@]}" -DTRY_ROW tests/direct_live_unwind.cpp "$work/try.o" -o "$work/throw"
    "$work/throw"
}

check_variant() {
    local fixture=$1 source=$2 arch obj
    "$coil" compile --root "$stdlib" --fold-calls off --auto-par off "$source" -o "$work/input.ccoil"
    for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
        opts=("$roots" "$arch" report "${hooks[@]}" --optimize --debug-lines --unwind-tables)
        "$host" "$work/input.ccoil" "${opts[@]}" >"$work/checked.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/checked.o" "$ARMATURE_TYPED_FIXTURES/$arch-$fixture.o"
            fi
            continue
        fi
        if [[ $arch == x86_64 ]]; then
            "$host" --source --root "$stdlib" "$source" "${opts[@]}" >"$work/source.o"
            cmp "$work/source.o" "$work/checked.o"
            scripts/run-linux-fixture.sh x86_64 "$work/walk" "tests/$fixture.c" "$work/checked.o" -DWALK_OWNER
            if [[ $fixture == direct_live_nested ]]; then check_exceptions; fi
        elif [[ $cross != --cross ]]; then
            continue
        fi
        "$host" "$work/input.ccoil" "$roots" "$arch" "${hooks[@]}" >"$work/plain.o"
        for obj in "$work/plain.o" "$work/checked.o"; do
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "tests/$fixture.c" "$obj"
        done
        LC_ALL=C python3 -B - "${arch%+v}" "$work/run" "$work/checked.o" "$fixture" "$source" <<'PYTHON'
from collections import Counter
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys

sys.path.insert(0, "testing")
from elf_functions import functions

arch, binary, obj, fixture, source = sys.argv[1:]
nested = fixture == "direct_live_nested"
multi = nested or fixture == "direct_live_multi"
branch = fixture == "direct_live_branch"
checked = branch or multi or fixture == "direct_live_checked"
machine, opcode = {"x86_64": (62, "0f0b"), "aarch64": (183, "000020d4"),
                   "riscv64": (243, "73001000")}[arch]

def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

symbols = {r[7]: (int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"}
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
assert sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames) == sorted(
    (pc, pc + n) for pc, n in symbols.values()), (arch, frames, symbols)
lines = {int(r[2], 0): int(r[1]) for r in map(str.split, readelf("-wL").splitlines())
         if len(r) >= 3 and r[0].endswith(fixture + ".coil") and r[1].isdigit()}
# An arm borrows on its indexing line. Its transfer retain is attributed
# to the enclosing if, so those positions can differ after formatting.
src = Path(source).read_text().splitlines()
def line(fragment):
    [number] = [i for i, text in enumerate(src, 1) if fragment in text]
    return number

reads = [line("rows, i)[flip(j)"), line("rows, i)[flip(flip"), line("row[flip(j)")]
borrows = [line("return rows[i]"), line("rows[0]"), line("rows[1]")]
retains = [borrows[0], line("let row = if first"), line("let row = if first")]
expected = {"fetch_row": reads[:2], "flip": reads + [reads[1]], "test_share": reads[:2],
            "test_borrow": borrows, "test_retain": retains, "test_read": reads,
            "test_length": reads + borrows, "report": reads + borrows,
            "test_release": reads * 2 + reads[:2]}
guards = expected["flip"] if checked else []
if checked:
    # The failure path releases the owner, then invokes flip at its original
    # call site to report the failing operation in the helper itself.
    expected["test_release"] += guards
    expected["flip"] = guards * 2
    if nested:
        expected["increment"] = [line("return increment(j)")]
        expected["report"] += [line("return j + 1"), line("return increment(j)")]
    elif branch:
        expected["report"] += [11, 13, 13]
    else:
        expected["report"] += [10, 11] if multi else [10]
calls = Counter((r[4], lines[int(r[0], 16) - (arch == "x86_64")])
                for r in map(str.split, readelf("-Wr").splitlines())
                if len(r) >= 5 and r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"})
assert calls == Counter((name, line) for name, rows in expected.items() for line in rows), (arch, calls)
traps = Counter(lines[symbols[name][0] + match.start()]
                for name, code in functions(Path(obj), machine).items()
                for match in re.finditer(re.escape(bytes.fromhex(opcode)), code))
# The fallback trap in the caller cannot be reached and has no reporter.
assert traps == Counter(expected["report"] + guards), (arch, traps)

# Each reporter writes hook order, trap reason and the failing MIR destination.
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
cases = [(1, 5, 2)] + [(1234568, 5, 7)] * 2 + [(1234568, 5, 8)] * 2
cases += [(12368, 5, 12)] * 2 + [(1, 5, 5), (1, 5, 8)]
if branch:
    # MAX fails on addition in the nonnegative arm, MIN on subtraction in
    # the negative arm. In case 11 the second call switches arms and fails.
    cases += [(123458, 1, 8)] * 3 + [(1238, 1, 8)] * 2
    cases += [(123458, 1, 5)] * 2 + [(1238, 1, 5)] * 2
elif checked:
    # No length/read of the inner row before overflow, even on the second flip.
    # INT64_MAX fails at the first operation even if its wrapped result
    # would overflow the multiply as well. Case 11 fails in flip number two.
    multiply = 3 if nested else 4
    cases += [(123458, 1, 2)] * 2 + [(123458, 1, multiply if multi else 2)] + [(1238, 1, 2)] * 2
    if multi:
        cases += [(123458, 1, multiply)] * 2 + [(1238, 1, multiply)] * 2
walk = ["-DWALK_OWNER"] if arch == "x86_64" else []
for case, record in enumerate(cases):
    result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, f"tests/{fixture}.c",
                             "tests/write_report.S", obj, f"-DBAD_LIVE={case}", *walk],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
    assert result.returncode == -(signal.SIGILL if arch == "x86_64" else signal.SIGTRAP), result
    assert result.stdout == struct.pack("<qqq", *record), (arch, case, result, record)
PYTHON
        echo "$arch $fixture checks passed"
    done
}

check_variant direct_live "$src"
sed 's/j \^ 1/j + 1/' "$src" >"$work/direct_live_checked.coil"
check_variant direct_live_checked "$work/direct_live_checked.coil"

# Keep caller line numbers unchanged while giving each operation a distinct line.
sed -e 's/return j \^ 1;/let inc = j + 1;\n    return inc * 3;/' -e '12d' "$src" >"$work/direct_live_multi.coil"
check_variant direct_live_multi "$work/direct_live_multi.coil"

sed '/return j \^ 1;/c\
    return if j < 0 {\
        0 - j\
    } else {\
        (j + 1) - 9223372036854775807\
    };' "$src" >"$work/direct_live_branch.coil"
check_variant direct_live_branch "$work/direct_live_branch.coil"

sed 's/j \^ 1/increment(j) * 3/' "$src" >"$work/direct_live_nested.coil"
cat >>"$work/direct_live_nested.coil" <<'COIL'

#[inline(never)]
fn increment(int j) -> int {
    return j + 1;
}
COIL
check_variant direct_live_nested "$work/direct_live_nested.coil"

# A literal exponent needs only the selected products, including when
# the result feeds a second call with the same row still live.
sed 's/j \^ 1/j ** 3/' "$src" >"$work/cube.coil"
"$host" --source --root "$stdlib" "$work/cube.coil" "$roots" x86_64 report "${hooks[@]}" \
    --optimize --unwind-tables >"$work/cube.o"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer \
    -DCUBE tests/direct_live_unwind.cpp "$work/cube.o" -o "$work/throw-cube"
"$work/throw-cube"

# A guard cannot replay floating-point conversions to predict an overflow.
sed 's/j \^ 1/((j as float) * 2.0) as int + 1/' "$src" >"$work/trapping.coil"
if "$host" --source --root "$stdlib" "$work/trapping.coil" "$roots" x86_64 report "${hooks[@]}" \
    >"$work/bad.o" 2>"$work/error"; then
    echo "Accepted a trapping call with a live owner" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -Fq 'live owner requires' "$work/error" || { cat "$work/error" >&2; exit 1; }
