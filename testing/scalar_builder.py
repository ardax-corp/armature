"""Reject stale handles and constructors with a compatible but unsafe ABI."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = "armature::flow::filled,armature::cse::scratch,Vec::with_capacity$scalar"
command = ["target/armature-emit", "x86_64", names, section, "--coil-unwind", "panic",
           "--defer", "queue_cleanup"]
valid = subprocess.run(command, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")


def reject(fmt, before, after, message):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


# Storage comes from the actual allocation, even if the name says scalar.
for storage in (2, 3):
    reject("BIBII", (16, 1, 0, 0, 1), (16, 1, 0, 0, storage),
           "incompatible MIR vector storage or constructor")
# The original constructor handle is stale at and after the loop header.
reject("BIII", (17, 9, 3, 1), (17, 9, 2, 1), "inactive MIR lane builder")
reject("BII", (10, 4, 3), (10, 4, 2), "inactive MIR element")
reject("BBIIIIII", (7, 3, 3, 2, 0, 2, 2, 9), (7, 3, 3, 2, 0, 2, 2, 3),
       "wrong MIR lane builder phi input")

# Only the final vector may be moved into the fresh object's reference slot.
reject("BIIII", (62, 13, 11, 2, 0), (62, 13, 11, 1, 0), "inactive MIR builder field transfer")
reject("BIIII", (62, 13, 11, 2, 0), (13, 13, 11, 2, 0), "expected owned MIR builder field transfer")
reject("BIIII", (62, 13, 11, 2, 0), (62, 13, 11, 2, 1), "invalid MIR object initializer value or slot")
reject("IIIBIIB", (1, 0, 2, 52, 19, 11, 0), (1, 0, 1, 52, 19, 11, 0),
       "expected single MIR builder reference field")
reject("BBII", (2, 1, 11, 0), (2, 1, 2, 0), "wrong MIR lane builder return")

# Four blocks and three entry instructions can also describe an ordinary
# loop. Add two unused constants to filled without changing its call label.
start = struct.pack("<IIIBIBI", 4, 0, 1, 8, 2, 0, 0)
assert data.count(start) == 1
at = data.index(start) + 8
end = at + 4 + 22
constants = b"".join(struct.pack("<BQI", 0, value, value) for value in (13, 14))
section.write_bytes(data[:at] + struct.pack("<I", 3) + data[at+4:end] + constants + data[end:])
loop = subprocess.run(command, capture_output=True, check=True)
assert loop.stdout.startswith(b"\x7fELF")
