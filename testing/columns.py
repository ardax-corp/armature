"""Both loop owners must follow the correct incoming edge and final transfer."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
command = ["target/armature-emit", "x86_64", "fill_buffers,Vec::with_capacity$scalar",
           section, "--coil-unwind", "panic", "--defer", "queue_cleanup"]
valid = subprocess.run(command, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")


def reject(fmt, before, after, message):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


phi = (7, 3, 29, 2, 0, 2, 2, 13)
for wrong in (9, 29):
    reject("BBIIIIII", phi, (*phi[:-1], wrong), "wrong MIR lane builder phi input")
reject("BBIIIIII", phi, (*phi[:5], 1, 2, 13), "wrong MIR lane builder phi input")
for stale in (2, 27):
    reject("BIII", (17, 13, 29, 12), (17, 13, stale, 12), "inactive MIR lane builder")
reject("BIIII", (62, 24, 20, 29, 2), (62, 24, 20, 27, 2), "inactive MIR builder field transfer")
reject("BIIII", (13, 23, 20, 27, 1), (62, 23, 20, 27, 1), "expected owned MIR builder field transfer")
reject("BIIB", (53, 36, 27, 0), (53, 36, 29, 0), "unexpected MIR cleanup word")

# Each handle is valid on its own. Swapping both on the back edge would
# silently reverse which owner is queued in each slot after one iteration.
first = (7, 3, 27, 2, 0, 1, 2, 9)
reject("BBIIIIIIBBIIIIII", first + phi, (*first[:-1], 13, *phi[:-1], 9),
       "inconsistent MIR element ownership at join")
reject("BIII", (34, 34, 0, 33), (34, 34, 1, 33), "wrong MIR builder home clear")
reject("IIIBIIB", (3, 0, 41, 52, 35, 20, 0), (3, 0, 37, 52, 35, 20, 0),
       "expected scalar and two MIR builder fields")
