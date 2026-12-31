"""Match the trap, reason and original MIR ID from both Coil handoffs."""
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys

from elf_functions import functions

arch, binary, *objects = sys.argv[1:]


def readelf(option, obj=objects[0]):
    return subprocess.check_output(["readelf", option, obj], text=True)


# Entry rows can refer to the same expression. Check exact instruction PCs.
machine, opcode = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch]


def layout(obj):
    code = functions(Path(obj), machine)
    symbols = {fields[-1]: int(fields[1], 16)
               for fields in map(str.split, readelf("-Ws", obj).splitlines())
               if len(fields) == 8 and fields[3] == "FUNC"}
    calls = {int(fields[0], 16) - (machine == 62)
             for fields in map(str.split, readelf("-Wr", obj).splitlines())
             if len(fields) >= 5 and fields[4] == "report"}
    return code, symbols, calls


code, symbols, calls = layout(objects[0])
rows = re.findall(r"direct\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
lines = {int(pc, 0): int(line) for line, pc in rows}
for line, op in enumerate(("add", "sub", "mul", "neg", "div", "rem", "left", "right")):
    name = "typed_checked_" + op
    start = symbols[name]
    branch, = [pc for pc in calls if start <= pc < start + len(code[name])]
    hard_trap = start + code[name].index(bytes.fromhex(opcode))
    assert lines[branch] == lines[hard_trap] == 35 + 5 * line, (arch, op, lines)


# A wrapping host followed by a checked sum has just one reporter.
# The entry row belongs to the host, but only line 167 may trap.
name = "typed_checked_wrapped"
start = symbols[name]
branch, = [pc for pc in calls if start <= pc < start + len(code[name])]
hard_trap = start + code[name].index(bytes.fromhex(opcode))
assert lines[start] == 166 and lines[branch] == lines[hard_trap] == 167, (arch, name, lines)

# Negative exponents and both product checks share the expression site.
name = "typed_checked_power"
start = symbols[name]
branch, = [pc for pc in calls if start <= pc < start + len(code[name])]
hard_trap = start + code[name].index(bytes.fromhex(opcode))
assert lines[branch] == lines[hard_trap] == 152, (arch, name, lines)

# In a build without source rows, one reporter call must serve all
# checks in the loop and one must serve both checks in the mixed case.
shared_code, shared_starts, shared_calls = layout(objects[2])
for name, checks in [("typed_series", 3), ("typed_checked_combo", 2), ("typed_checked_choices", 2)]:
    start = symbols[name]
    pcs = sorted(pc for pc in calls if start <= pc < start + len(code[name]))
    assert len(pcs) == checks, (arch, name, pcs)
    if name == "typed_checked_combo":
        assert sorted(lines[pc] for pc in pcs) == [86, 87]
    if name == "typed_checked_choices":
        assert sorted(lines[pc] for pc in pcs) == [139, 140]
    start = shared_starts[name]
    assert sum(start <= pc < start + len(shared_code[name]) for pc in shared_calls) == 1
    assert len(shared_code[name]) < len(code[name]), (arch, name)

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
combo_sites = []
power_sites = []
for call, reason in [
    ("wrapped(MAXIMUM-1,1)", 1),
    ("add(MAXIMUM,1)", 1), ("sub(MINIMUM,1)", 1), ("mul(MINIMUM,-1)", 1),
    ("neg(MINIMUM)", 1), ("div(MINIMUM,-1)", 1), ("div(1,0)", 2),
    ("combo(MAXIMUM,1)", 1), ("combo(1,0)", 2), ("combo(MINIMUM+1,-1)", 1),
    ("choices(2,MAXIMUM,MAXIMUM)", 1),
    ("power(0,-1)", 3), ("power(-1,MINIMUM)", 3),
    ("power(MAXIMUM,2)", 1), ("power(2,63)", 1),
    ("rem(1,0)", 2), ("left(1,-1)", 4), ("right(1,64)", 4),
]:
    records = []
    for obj in (objects if call.startswith(("combo", "choices", "power")) else objects[:2]):
        result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary,
                                 "tests/typed_overflow_run.c", "tests/write_report.S", obj,
                                 "-DTEST_CALL=typed_checked_" + call],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        assert result.returncode == -trap, (arch, call, obj, result.returncode, result.stderr)
        count, code, site = struct.unpack("<QQQ", result.stdout)
        assert (count, code) == (1, reason), (arch, call, obj, code)
        records.append(site)
    assert len(set(records)) == 1, (arch, call, records)
    if call.startswith("power"):
        power_sites.append(records[0])
    if call.startswith("combo"):
        combo_sites.append(records[0])
assert len(set(power_sites)) == 1, (arch, power_sites)
assert combo_sites[0] != combo_sites[1] == combo_sites[2], (arch, combo_sites)
