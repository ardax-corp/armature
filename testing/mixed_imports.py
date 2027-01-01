"""Verify ownership-mask calls, source locations and unwind ranges across objects."""
import os
from pathlib import Path
import re
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, "LC_ALL": "C"})


root = Path(sys.argv[1])
arch = sys.argv[2]
image = root / "mixed-imports"
source = Path("adapters/fixtures/lanes.coil").read_text().splitlines()


def line(fragment):
    number, = [i for i, text in enumerate(source, 1) if fragment in text]
    return number


provider = {"mixed_choice", "private_mixed_choice"}
caller = {"forward_mixed", "private_forward_mixed", "gather_mixed", "matches_mixed"}
entries = provider | caller


def symbols(path):
    return {row[7]: (int(row[1], 16), int(row[2]))
            for row in map(str.split, run("readelf", "-Ws", path).splitlines())
            if len(row) == 8 and row[3] == "FUNC" and row[6] != "UND" and row[7] in entries}


linked = symbols(image)
assert linked.keys() == entries, linked
expected = {address: (name, line("fn " + name.removeprefix("private_") + "(") + 1)
            for name, (address, _) in linked.items()}
# Public wrappers have no source call. Each passes the private mask address.
calls = {
    "mixed_choice": ("private_mixed_choice", None),
    "forward_mixed": ("private_forward_mixed", None),
    "gather_mixed": ("private_forward_mixed", line("v.push(forward_mixed(")),
    "matches_mixed": ("private_forward_mixed", line("== forward_mixed(")),
    "private_forward_mixed": ("private_mixed_choice", line("return mixed_choice(")),
}
for role, names in (("provider", provider), ("caller", caller)):
    obj = root / f"{role}.o"
    plain = root / f"plain-{role}.o"
    relative = symbols(obj)
    assert relative.keys() == names, (arch, role, relative)
    for section in (".text", ".eh_frame"):
        assert run("readelf", "-x", section, obj) == run("readelf", "-x", section, plain), section
    frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", run("readelf", "-wf", obj))
    ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
    assert ranges == sorted((pc, pc + size) for pc, size in relative.values()), (arch, role, ranges)
    for row in map(str.split, run("readelf", "-Wr", obj).splitlines()):
        if len(row) < 5 or row[4] not in entries:
            continue
        # The x86 relocation points one byte past the call opcode.
        pc = int(row[0], 16) - (arch == "x86_64")
        name, = [key for key, (base, size) in relative.items() if base <= pc < base + size]
        target, number = calls.pop(name)
        assert row[4] == target, (arch, name, target, row)
        if number is not None:
            expected[linked[name][0] + pc - relative[name][0]] = (name, number)
assert not calls, calls

for address, (name, number) in expected.items():
    actual = run("addr2line", "-f", "-e", image, hex(address)).splitlines()
    assert actual[0] == name and actual[1].endswith(f"lanes.coil:{number}"), (arch, name, number, actual)
