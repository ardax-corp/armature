"""Compare indexed access ordering and trap sites against the format 35 importer."""
from collections import Counter
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys

from elf_functions import functions

arch, binary, obj, reference, fixture = sys.argv[1:]
machine, opcode = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch]


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


if fixture == "direct_reads":
    source = "samples"
    reads = Counter([35, 40, 45, 50, 55, 55])
    writes = Counter()
    failures = reads + Counter([55])  # read_pair also checks the sum.
    define = "BAD_READ"
    cases = [(22, 1, 5), (10, 5, 3), (21, 5, 4), (21, 5, 4), (10, 5, 3)]
else:
    assert fixture == "direct_writes"
    source = "writes"
    reads = Counter([25, 26])
    writes = Counter([5, 10, 15, 20, 26, 27])
    failures = reads + writes
    define = "BAD_WRITE"
    cases = [(10, 5, 3)] * 4 + [(21, 5, 4)]

rows = re.findall(rf"{source}\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
lines = {int(pc, 0): int(line) for line, pc in rows}
for name, expected in [("test_length", reads + writes), ("test_read", reads),
                       ("test_write", writes), ("report", failures)]:
    calls = [int(r[0], 16) - (machine == 62) for r in map(str.split, readelf("-Wr").splitlines())
             if len(r) >= 5 and r[4] == name]
    assert Counter(lines[pc] for pc in calls) == expected, (arch, name, lines)

symbols = {r[-1]: int(r[1], 16) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC"}
traps = Counter()
for name, code in functions(Path(obj), machine).items():
    for match in re.finditer(re.escape(bytes.fromhex(opcode)), code):
        traps[lines[symbols[name] + match.start()]] += 1
assert traps == failures, (arch, traps)

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
# Each record carries 100 * writes + 10 * length queries + reads, reason and MIR destination.
for case, expected in enumerate(cases):
    for image, options in [(obj, []), (reference, ["-DARCHIVE"])]:
        result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, f"tests/{fixture}.c",
                                 "tests/write_report.S", image, f"-D{define}={case}", *options],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        assert result.returncode == -(signal.SIGILL if machine == 62 else signal.SIGTRAP), result
        record = struct.unpack("<qqq", result.stdout)
        assert record == expected, (arch, image, case, record)
