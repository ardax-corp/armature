"""Match allocation, failure report and native trap PCs to the same literal."""
from collections import Counter
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys

from elf_functions import functions

arch, binary, obj = sys.argv[1:]
machine, opcode = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch]


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


rows = re.findall(r"direct_arrays\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
lines = {int(pc, 0): int(line) for line, pc in rows}
expected = Counter([5, 10, 15, 20, 26, 28, 33, 38])
for name in ("test_array", "report"):
    calls = [int(r[0], 16) - (machine == 62) for r in map(str.split, readelf("-Wr").splitlines())
             if len(r) >= 5 and r[4] == name]
    assert Counter(lines[pc] for pc in calls) == expected, (arch, name, lines)

symbols = {r[-1]: int(r[1], 16) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC"}
traps = Counter()
for name, code in functions(Path(obj), machine).items():
    for match in re.finditer(re.escape(bytes.fromhex(opcode)), code):
        traps[lines[symbols[name] + match.start()]] += 1
assert traps == expected, (arch, traps)

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
sites = set()
for short in (0, 1):
    result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, "tests/direct_arrays.c",
                             "tests/write_report.S", obj, f"-DFAIL_ARRAY={short}"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
    assert result.returncode == -(signal.SIGILL if machine == 62 else signal.SIGTRAP), result
    calls, reason, site = struct.unpack("<QQQ", result.stdout)
    assert (calls, reason) == (1, 0)
    sites.add(site)
assert len(sites) == 2, sites
