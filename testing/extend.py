"""Reject mismatched range-copy destinations, lane forms and cleanup homes."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = "coil::words::prepend$inst$int,Vec::with_capacity$scalar"
command = ["target/armature-emit", "x86_64", names, section, "--coil-unwind", "panic",
           "--defer", "queue_cleanup"]
assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")


def reject(fmt, before, after, reason):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and reason.encode() in run.stderr, run


host = (28, 28, 0, 174, 0, 4, 6, 1, 9, 8)
for i, bad, reason in [(3, 113, "unexpected MIR cleanup word"),
                       (5, 3, "unexpected MIR cleanup word"),
                       (6, 5, "inactive MIR vector fill"),
                       (7, 6, "expected borrowed MIR reference argument")]:
    reject("BIBIBIIIII", host, (*host[:i], bad, *host[i + 1:]), reason)

reject("BBBII", (6, 2, 0, 32, 6), (6, 2, 0, 32, 5), "inactive MIR vector comparison")
reject("BBBIII", (4, 5, 0, 34, 32, 33), (4, 5, 0, 34, 33, 32), "unexpected MIR cleanup word")
loop = (66, 41, 0, 29, 8, 2, 6, 1, 2, 1, 30, 1, 42)
for i, bad, reason in [(5, 1, "unexpected MIR tag"), (6, 5, "inactive MIR vector fill"),
                       (7, 3, "unexpected MIR tag"), (8, 0, "unexpected MIR tag"),
                       (9, 6, "expected borrowed MIR reference argument"),
                       (10, 1, "unsupported MIR type 3"), (11, 3, "unexpected MIR tag")]:
    reject("BIBIIBIBBIIBI", loop, (*loop[:i], bad, *loop[i + 1:]), reason)
reject("BIIB", (52, 47, 41, 0), (52, 47, 6, 0), "unexpected MIR cleanup word")
reject("BIII", (34, 56, 0, 55), (34, 56, 1, 55), "wrong MIR range owner")
reject("BIIB", (53, 48, 5, 0), (53, 48, 6, 0), "wrong MIR range owner")
for storage in (2, 3):
    reject("BIBII", (16, 1, 0, 0, 1), (16, 1, 0, 0, storage),
           "incompatible MIR vector storage or constructor")

# Generated endpoint checks and the host bailout share the original
# vector load's source span. Never expose a temporary SSA ID as a site.
shifted = section.with_name("shifted.cnmir")
subprocess.run(["target/archive-build/debug/armature-select", section.with_name("buffers.ccoil"), "--closure",
                "shifted", shifted], check=True, capture_output=True)
command[2:4] = ["shifted,Vec::with_capacity$scalar", shifted]
source = Path("adapters/fixtures/buffers.coil").read_bytes()
for options in ([], ["--optimize"]):
    run = subprocess.run(command + options, capture_output=True, check=True)
    records = [tuple(map(int, row.split())) for row in run.stderr.splitlines()]
    body = [r for r in records if r[1] == 0]
    assert all(r[2] < 58 for r in body), body
    loads = [r for r in body if r[2] == 42]
    assert len(loads) == 1 and source[loads[0][4]:loads[0][5]] == b"i + offset", loads
