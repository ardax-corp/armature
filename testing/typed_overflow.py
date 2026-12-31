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


def readelf(option):
    return subprocess.check_output(["readelf", option, objects[0]], text=True)


# Entry rows can refer to the same expression. Check exact instruction PCs.
machine, opcode = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch]
code = functions(Path(objects[0]), machine)
symbols = {fields[-1]: int(fields[1], 16)
           for fields in map(str.split, readelf("-Ws").splitlines())
           if len(fields) == 8 and fields[3] == "FUNC"}
calls = {int(fields[0], 16) - (machine == 62)
         for fields in map(str.split, readelf("-Wr").splitlines())
         if len(fields) >= 5 and fields[4] == "report"}
rows = re.findall(r"direct\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
lines = {int(pc, 0): int(line) for line, pc in rows}
for line, op in enumerate(("add", "sub", "mul", "neg", "div", "rem", "left", "right")):
    name = "typed_checked_" + op
    start = symbols[name]
    branch, = [pc for pc in calls if start <= pc < start + len(code[name])]
    hard_trap = start + code[name].index(bytes.fromhex(opcode))
    assert lines[branch] == lines[hard_trap] == 35 + 5 * line, (arch, op, lines)


resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
for call, reason in [
    ("add(MAXIMUM,1)", 1), ("sub(MINIMUM,1)", 1), ("mul(MINIMUM,-1)", 1),
    ("neg(MINIMUM)", 1), ("div(MINIMUM,-1)", 1), ("div(1,0)", 2),
    ("rem(1,0)", 2), ("left(1,-1)", 4), ("right(1,64)", 4),
]:
    records = []
    for obj in objects:
        result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary,
                                 "tests/typed_overflow_run.c", "tests/write_report.S", obj,
                                 "-DTEST_CALL=typed_checked_" + call],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        assert result.returncode == -trap, (arch, call, obj, result.returncode, result.stderr)
        count, code, site = struct.unpack("<QQQ", result.stdout)
        assert (count, code) == (1, reason), (arch, call, obj, code)
        records.append(site)
    assert records[0] == records[1], (arch, call, records)
