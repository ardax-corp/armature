"""Check pair call instructions against their source rows and unwind ranges."""
import re
import subprocess
import sys
from collections import Counter
from pathlib import Path

from elf_functions import functions

arch, group, obj, *reference = sys.argv[1:]


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


if group == "direct_select":
    source = "direct_pairs.coil"
    expected = [("typed_pair_source", 13)]
else:
    source = "pairs.coil"
    expected = [
        ("choice", 13), ("reading", 26), ("values", 36), ("doubles", 47),
        ("values", 53), ("integers", 64), ("swap_flags", 75),
        ("maybe_flag", 89), ("flagged_number", 104),
    ]

lines = {int(row[2], 0): int(row[1]) for row in map(str.split, readelf("-wL").splitlines())
         if len(row) >= 3 and row[0].endswith(source) and row[1].isdigit()}
calls = []
for row in map(str.split, readelf("-Wr").splitlines()):
    if len(row) < 5 or row[2] not in {"R_X86_64_PLT32", "R_AARCH64_CALL26",
                                     "R_RISCV_CALL", "R_RISCV_CALL_PLT"}:
        continue
    pc = int(row[0], 16) - (arch == "x86_64")
    calls.append((row[4], lines.get(pc)))
assert Counter(calls) == Counter(expected), (arch, calls)

symbols = [(int(row[1], 16), int(row[2])) for row in map(str.split, readelf("-Ws").splitlines())
             if len(row) == 8 and row[3] == "FUNC"]
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
assert ranges == sorted((pc, pc + size) for pc, size in symbols), (arch, ranges, symbols)

# Report code size without pinning a specific instruction selection.
if reference:
    machine = {"x86_64": 62, "aarch64": 183, "riscv64": 243, "riscv64+v": 243}[arch]
    typed, archived = [functions(Path(path), machine) for path in (obj, reference[0])]
    assert typed.keys() == archived.keys() and len(typed) == 18
    assert not subprocess.check_output(["nm", "-u", obj]).strip()
    print(f"{arch} pair function bytes: typed={sum(map(len, typed.values()))} "
          f"format35={sum(map(len, archived.values()))}, identical bodies={typed == archived}")
