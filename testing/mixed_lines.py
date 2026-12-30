"""Check public entries, generated implementations and redirected calls."""
from pathlib import Path
import os
import re
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, "LC_ALL": "C"})


root = Path(sys.argv[1])
arch = sys.argv[2]
obj = root / "mixed-pairs.o"
image = root / "mixed-pairs"
plain = root / "plain-mixed.o"
for section in (".text", ".eh_frame"):
    assert run("readelf", "-x", section, obj) == run("readelf", "-x", section, plain), section

source = Path("adapters/fixtures/lanes.coil").read_text().splitlines()


def line(fragment):
    number, = [i for i, text in enumerate(source, 1) if fragment in text]
    return number


entries = {
    "gather_mixed": line("fn gather_mixed(") + 1,
    "matches_mixed": line("fn matches_mixed(") + 1,
    "mixed_choice": line("fn mixed_choice(") + 1,
    "forward_mixed": line("fn forward_mixed(") + 1,
}
for name in ("forward_mixed", "mixed_choice"):
    entries["private_" + name] = entries[name]


def symbols(path):
    result = {}
    for record in run("readelf", "-Ws", path).splitlines():
        fields = record.split()
        if len(fields) >= 8 and fields[3] == "FUNC" and fields[7] in entries:
            result[fields[7]] = (int(fields[1], 16), int(fields[2]))
    assert result.keys() == entries.keys(), result
    return result


linked = symbols(image)
relative = symbols(obj)
expected = {linked[name][0]: (name, number) for name, number in entries.items()}
calls = {
    "gather_mixed": ("private_forward_mixed", line("v.push(forward_mixed(")),
    "matches_mixed": ("private_forward_mixed", line("== forward_mixed(")),
    "private_forward_mixed": ("private_mixed_choice", line("return mixed_choice(")),
}
# Relocations name the x86 displacement or the first ARM/RISC-V instruction.
for offset, target in re.findall(
    r"^([0-9a-f]+)\s+.*\s(private_forward_mixed|private_mixed_choice) [+-]",
    run("readelf", "-Wr", obj), re.M,
):
    pc = int(offset, 16) - (arch == "x86_64")
    caller, = [name for name, (base, size) in relative.items() if base <= pc < base + size]
    if caller in ("mixed_choice", "forward_mixed"):
        assert target == "private_" + caller
        continue
    callee, number = calls.pop(caller)
    assert callee == target
    expected[linked[caller][0] + pc - relative[caller][0]] = (caller, number)
assert not calls, calls
for address, (name, number) in expected.items():
    actual = run("addr2line", "-f", "-e", image, hex(address)).splitlines()
    assert actual[0] == name and actual[1].endswith(f"lanes.coil:{number}"), (name, number, actual)

# The same forwarder also supports the ordinary runtime entry without
# the private argument, deferred cleanup or a generated implementation.
ordinary = root / "rc-forward.o"
hit, = re.findall(r"^([0-9a-f]+)\s+.*\smixed_choice [+-]", run("readelf", "-Wr", ordinary), re.M)
pc = int(hit, 16) - (arch == "x86_64")
rows = {
    int(address, 0): int(number)
    for number, address in re.findall(
        r"lanes\.coil\s+(\d+)\s+(\S+)\s+x", run("readelf", "-wL", ordinary)
    )
}
assert rows[pc] == line("return mixed_choice("), (arch, pc, rows)
