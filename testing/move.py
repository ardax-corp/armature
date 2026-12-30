"""Only the result of the adjacent checked call may move into the vector."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = ("build_buffers,Vec::with_capacity$ptr,buffers,"
         "Vec::with_capacity$scalar,Vec::with_capacity$bytes")
command = ["target/armature-emit", "x86_64", names, section, "--coil-unwind", "panic"]
cleanup = ["--defer", "queue_cleanup"]
assert subprocess.run(command + cleanup, capture_output=True, check=True).stdout.startswith(b"\x7fELF")
missing = subprocess.run(command, capture_output=True)
assert missing.returncode and not missing.stdout


def reject(fmt, before, after, reason):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command + cleanup, capture_output=True)
    assert run.returncode and not run.stdout and reason.encode() in run.stderr, run


push = (60, 9, 17, 8)
reject("BIII", push, (17, 9, 17, 8), "expected immediate owned MIR append")
for item in (0, 1, 3, 17):
    reject("BIII", push, (60, 9, 17, item), "wrong MIR owned append value")
reject("BIII", push, (60, 9, 8, 8), "wrong MIR owned append value")
reject("BIII", push, (60, 9, 1, 8), "inactive MIR lane builder")
# A temporary cannot escape through a loop phi or replace the returned vector.
reject("BBIIIIII", (7, 3, 17, 2, 0, 1, 2, 9), (7, 3, 17, 2, 0, 1, 2, 8),
       "wrong MIR lane builder phi input")
reject("IIBBII", (3, 0, 2, 1, 17, 0), (3, 0, 2, 1, 8, 0), "wrong MIR lane builder return")
for storage in (1, 3):
    reject("BIBII", (16, 1, 0, 0, 2), (16, 1, 0, 0, storage),
           "incompatible MIR vector storage or constructor")

# Force signed overflow on the second loop increment. At that point the
# child has already moved, so the cleanup record must contain only the
# updated vector. Use a disposable section for this synthetic case.
one = struct.pack("<BQIBQI", 0, 0, 2, 0, 1, 12)
assert data.count(one) == 1
section.write_bytes(data.replace(one, struct.pack("<BQIBQI", 0, 0, 2, 0, 1 << 63, 12)))
obj = section.with_suffix(".o")
for arch in sys.argv[2:] or ["x86_64"]:
    command[1] = arch
    for flags in ([], ["--optimize"]):
        obj.write_bytes(subprocess.run(command + cleanup + flags, capture_output=True, check=True).stdout)
        subprocess.run(["scripts/run-linux-fixture.sh", arch, obj.with_suffix(".test"),
                        "-DMOVE_OVERFLOW", "tests/self_move.c", obj], check=True)
