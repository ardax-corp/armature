"""Compare read ordering and trap sites against the format 35 importer."""
from collections import Counter
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys

from elf_functions import functions

arch, binary, obj, reference = sys.argv[1:]
machine, opcode = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch]


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


rows = re.findall(r"samples\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
lines = {int(pc, 0): int(line) for line, pc in rows}
accesses = Counter([35, 40, 45, 50, 55, 55])
failures = accesses + Counter([55])  # read_pair also checks the sum.
for name in ("test_length", "test_read", "report"):
    calls = [int(r[0], 16) - (machine == 62) for r in map(str.split, readelf("-Wr").splitlines())
             if len(r) >= 5 and r[4] == name]
    expected = failures if name == "report" else accesses
    assert Counter(lines[pc] for pc in calls) == expected, (arch, name, lines)

symbols = {r[-1]: int(r[1], 16) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC"}
traps = Counter()
for name, code in functions(Path(obj), machine).items():
    for match in re.finditer(re.escape(bytes.fromhex(opcode)), code):
        traps[lines[symbols[name] + match.start()]] += 1
assert traps == failures, (arch, traps)

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
# Each record carries 10 * length queries + reads, reason and MIR destination.
for case, expected in enumerate([(22, 1, 5), (10, 5, 3), (21, 5, 4), (21, 5, 4), (10, 5, 3)]):
    for image, options in [(obj, []), (reference, ["-DARCHIVE"])]:
        result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, "tests/direct_reads.c",
                                 "tests/write_report.S", image, f"-DBAD_READ={case}", *options],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        assert result.returncode == -(signal.SIGILL if machine == 62 else signal.SIGTRAP), result
        record = struct.unpack("<qqq", result.stdout)
        assert record == expected, (arch, image, case, record)
