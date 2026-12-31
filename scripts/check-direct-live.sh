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
frontend=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${frontend[@]}" -o "$work/input.ccoil"
roots=live_at,live_twice,live_join
hooks=(--typed --array-len test_length --array-borrow test_borrow --retain-return test_retain
       --array-read test_read --share-row test_share --release test_release)

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    opts=("$roots" "$arch" report "${hooks[@]}" --optimize --debug-lines --unwind-tables)
    "$host" "$work/input.ccoil" "${opts[@]}" >"$work/checked.o"
    if [[ $arch == *-* ]]; then
        if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            cp "$work/checked.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_live.o"
        fi
        continue
    fi
    if [[ $arch == x86_64 ]]; then
        "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
        cmp "$work/source.o" "$work/checked.o"
        scripts/run-linux-fixture.sh x86_64 "$work/walk" tests/direct_live.c "$work/checked.o" -DWALK_OWNER
    elif [[ ${1:-} != --cross ]]; then
        continue
    fi
    "$host" "$work/input.ccoil" "$roots" "$arch" "${hooks[@]}" >"$work/plain.o"
    for obj in "$work/plain.o" "$work/checked.o"; do
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/direct_live.c "$obj"
    done
    LC_ALL=C python3 -B - "${arch%+v}" "$work/run" "$work/checked.o" <<'PYTHON'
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

arch, binary, obj = sys.argv[1:]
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
         if len(r) >= 3 and r[0].endswith("direct_live.coil") and r[1].isdigit()}
reads = [15, 20, 26]
borrows = [5, 25, 25]
expected = {"fetch_row": [15, 20], "flip": [15, 20, 20, 26], "test_share": [15, 20],
            "test_borrow": borrows, "test_retain": borrows, "test_read": reads,
            "test_length": reads + borrows, "report": reads + borrows,
            "test_release": reads * 2 + [15, 20]}
calls = Counter((r[4], lines[int(r[0], 16) - (arch == "x86_64")])
                for r in map(str.split, readelf("-Wr").splitlines())
                if len(r) >= 5 and r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"})
assert calls == Counter((name, line) for name, rows in expected.items() for line in rows), (arch, calls)
traps = Counter(lines[symbols[name][0] + match.start()]
                for name, code in functions(Path(obj), machine).items()
                for match in re.finditer(re.escape(bytes.fromhex(opcode)), code))
assert traps == Counter(expected["report"]), (arch, traps)

# Each reporter writes hook order, bounds reason and the failing MIR destination.
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
cases = [(1, 5, 2)] + [(1234568, 5, 7)] * 2 + [(1234568, 5, 8)] * 2
cases += [(12368, 5, 12)] * 2 + [(1, 5, 5), (1, 5, 8)]
walk = ["-DWALK_OWNER"] if arch == "x86_64" else []
for case, record in enumerate(cases):
    result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, "tests/direct_live.c",
                             "tests/write_report.S", obj, f"-DBAD_LIVE={case}", *walk],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
    assert result.returncode == -(signal.SIGILL if arch == "x86_64" else signal.SIGTRAP), result
    assert result.stdout == struct.pack("<qqq", *record), (arch, case, result, record)
PYTHON
    echo "$arch direct live row checks passed"
done

# Checked addition could trap while the caller still holds its row.
sed 's/j \^ 1/j + 1/' "$src" >"$work/trapping.coil"
if "$host" --source --root "$stdlib" "$work/trapping.coil" "$roots" x86_64 report "${hooks[@]}" \
    >"$work/bad.o" 2>"$work/error"; then
    echo "Accepted a trapping call with a live owner" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -Fq 'live owner requires a nontrapping scalar helper' "$work/error" || { cat "$work/error" >&2; exit 1; }
