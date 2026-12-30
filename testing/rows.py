"""Reject malformed initializers before transferring fresh elements."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
command = ["target/armature-emit", "x86_64", "build_rows,Vec::with_capacity$ptr",
           section, "--coil-unwind", "panic", "--defer", "queue_cleanup"]
assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")


def reject(fmt, before, after, reason):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and reason.encode() in run.stderr, run


reject("BIII", (60, 19, 26, 13), (60, 19, 26, 1), "wrong MIR owned append value")
reject("BIII", (60, 19, 26, 13), (17, 19, 26, 13), "unsupported MIR vector builder effect")
for owner in (2, 13, 26):
    reject("BIIII", (13, 15, 13, 1, 0), (13, 15, 13, owner, 0),
           "expected borrowed MIR reference argument")
reject("BIIII", (54, 16, 13, 4, 1), (54, 16, 13, 4, 0),
       "invalid MIR object initializer value or slot")
reject("BIIII", (54, 16, 13, 4, 1), (54, 16, 26, 4, 1),
       "invalid MIR object initializer target")
reject("IIIB", (4, 0, 86, 52), (4, 0, 85, 52), "invalid MIR object reference layout")
reject("IIIB", (4, 0, 86, 52), (4, 0, 90, 52), "invalid MIR object scalar initializer")
# The loop phi is valid, but the next iteration's index is not yet defined.
reject("BIIII", (54, 16, 13, 4, 1), (54, 16, 13, 22, 1),
       "MIR does not form a well-typed graph")
