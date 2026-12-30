"""Verify ownership and cleanup for a nested constructor group."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = "batch,buffers,Vec::with_capacity$scalar,Vec::with_capacity$bytes"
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
