"""Verify ownership and cleanup for a nested constructor group."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = "batch,choose_batch,buffers,Vec::with_capacity$scalar,Vec::with_capacity$bytes"
command = ["target/armature-emit", "x86_64", names, section, "--coil-unwind", "panic"]
cleanup = ["--defer", "queue_cleanup"]
valid = subprocess.run(command + cleanup, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")
missing = subprocess.run(command, capture_output=True)
assert missing.returncode and not missing.stdout


def reject(fmt, before, after, message):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command + cleanup, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


# No duplicate child, early move, missing move or overwritten cleanup slot.
reject("BIIII", (13, 9, 5, 3, 2), (13, 9, 5, 2, 2), "invalid MIR child field ownership")
reject("BIIII", (13, 7, 5, 2, 0), (62, 7, 5, 2, 0), "invalid MIR child field ownership")
reject("BIIII", (62, 7, 3, 2, 2), (13, 7, 3, 2, 2), "invalid MIR child field ownership")
reject("BIII", (34, 15, 1, 14), (34, 15, 0, 14), "unexpected MIR cleanup word")
reject("BIIB", (53, 11, 1, 0), (53, 11, 2, 0), "unexpected MIR cleanup word")

# A phi cannot reuse a sibling arm's handle or the common first child.
phi = (7, 3, 8, 2, 1, 5, 2, 7)
for wrong in (3, 5):
    reject("BBIIIIII", phi, (*phi[:-1], wrong), "wrong MIR child phi owner")
reject("BIIIBI", (34, 23, 1, 22, 8, 12), (34, 23, 0, 22, 8, 12), "unexpected MIR cleanup word")
reject("BIIII", (13, 17, 13, 8, 2), (13, 17, 13, 3, 2), "invalid MIR child field ownership")

# Both orderings represent the same join, regardless of predecessor order.
encoded = struct.pack("<BBIIIIII", *phi)
reverse = struct.pack("<BBIIIIII", *phi[:4], *phi[6:], *phi[4:6])
section.write_bytes(data.replace(encoded, reverse))
assert subprocess.run(command + cleanup, capture_output=True, check=True).stdout == valid.stdout
