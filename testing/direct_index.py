"""Check indexed access ordering and trap sites, comparing format 35 where supported."""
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


borrows = retains = releases = extra_lengths = Counter()
images = [(obj, [])]
extra_calls = []
if fixture in ("direct_replace", "direct_keep"):
    assert reference == "-"
    text = fixture == "direct_keep"
    source = "text_rows" if text else "nested"
    reads = writes = Counter()
    failures = extra_lengths = Counter({5: 1 if text else 2})
    releases = Counter({5: 1 if text else 5})
    extra_calls = [("test_replace", failures), ("test_keep" if text else "test_share", failures)]
    if text:
        retains = failures
    define = "BAD_REPLACE"
    # Both original and copied children, with borrowed and consuming calls.
    cases = [(2346, 5, 3)] * 4 if text else [(146, 5, 5)] * 4 + [(18476, 5, 5)] * 4
elif fixture == "direct_returned":
    assert reference == "-"
    source = "direct_returned"
    borrows = retains = Counter([5])
    reads = Counter([15, 20])
    writes = Counter()
    extra_lengths = Counter([10])
    calls = Counter([10, 15, 20])
    extra_calls = [("fetch_row", calls), ("test_share", calls)]
    releases = calls + calls + reads
    failures = reads + borrows
    define = "BAD_RETURNED"
    # No owner before a failed fetch. Failed scalar reads release both
    # the original row and the share, even when their handle bits alias.
    cases = [(1, 5, 2), (1234568, 5, 6), (1234568, 5, 6)]
elif fixture in ("direct_owned", "direct_borrow_joins"):
    # The format 35 importer does not handle these owning joins.
    assert reference == "-"
    source = "direct_owned"
    borrows = Counter([6, 8, 16, 26, 28, 36, 38, 46, 48])
    reads = Counter([30, 40, 50])
    writes = Counter()
    extra_lengths = Counter([10, 20])
    failures = reads + borrows
    define = "BAD_JOIN"
    # Event digits: outer length, borrow, retain, inner length, read, release.
    cases = [(1, 5, 6), (1, 5, 9)]
    if fixture == "direct_owned":
        retains = Counter([5, 5, 15, 15, 25, 25, 35, 35, 45, 45])
        releases = extra_lengths + reads + reads
        cases += [(12346, 5, 11)] * 3
    else:
        imports = {r[7] for r in map(str.split, readelf("-Ws").splitlines())
                   if len(r) >= 8 and r[6] == "UND"}
        assert imports == {"test_borrow", "test_read", "test_length", "report"}, (arch, imports)
        cases += [(124, 5, 11)] * 3
elif fixture == "direct_elements":
    source = "elements"
    borrows = Counter([5, 10, 15, 20, 25, 25, 30, 30, 35, 41, 46, 46, 51, 60, 69])
    retains = Counter([5, 10, 30])
    reads = Counter([15, 25, 36, 36, 41, 46, 46, 46, 55, 62, 64, 72])
    writes = Counter()
    extra_lengths = Counter([20, 41, 52])
    failures = reads + borrows + Counter([36, 36, 41, 46, 46, 75])
    define = "BAD_ELEMENT"
    cases = [(10, 5, 2), (120, 5, 4), (230, 5, 6), (131, 5, 7), (120, 5, 10)]
elif fixture == "direct_reads":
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
for name, expected in [("test_length", reads + writes + borrows + extra_lengths),
                       ("test_borrow", borrows), ("test_retain", retains), ("test_read", reads),
                       ("test_release", releases), ("test_write", writes), ("report", failures)] + extra_calls:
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

# Check cross-compiled objects even when the target runner is unavailable.
if binary == "-":
    sys.exit(0)

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
if reference == "-" and arch == "x86_64" and fixture != "direct_borrow_joins":
    images = [(obj, ["-DWALK_OWNER"])]
    subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, f"tests/{fixture}.c",
                    obj, "-DWALK_OWNER"], check=True, timeout=30)
if reference != "-":
    images.append((reference, ["-DARCHIVE"]))
# Each record carries hook activity, reason and MIR destination.
for case, expected in enumerate(cases):
    for image, options in images:
        result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, f"tests/{fixture}.c",
                                 "tests/write_report.S", image, f"-D{define}={case}", *options],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        assert result.returncode == -(signal.SIGILL if machine == 62 else signal.SIGTRAP), result
        record = struct.unpack("<qqq", result.stdout)
        assert record == expected, (arch, image, case, record)
