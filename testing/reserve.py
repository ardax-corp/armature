"""Mutate a selected format-35 constructor without changing its layout."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
name = "string::formatting::begin,Vec::with_capacity$bytes"
command = ["target/armature-emit", "x86_64", name, section, "--coil-unwind", "panic"]
cleanup = ["--defer", "queue_cleanup"]
alloc = struct.pack("<BIBII", 16, 1, 0, 0, 3)
keep = struct.pack("<BIIB", 52, 4, 1, 0)


def reservation(host=113, capacity=0):
    return struct.pack("<BIBIBIII", 28, 3, 0, host, 0, 2, 1, capacity)


reserve = reservation()
ret = struct.pack("<BBI", 2, 1, 1)
body = alloc + keep + reserve + ret
assert data.count(body) == 1
valid = subprocess.run(command + cleanup, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")


def reject(replacement, message, flags=cleanup):
    section.write_bytes(data.replace(body, replacement))
    run = subprocess.run(command + flags, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


reject(body, "unsupported managed MIR instruction 8", [])
reject(alloc[:-4] + struct.pack("<I", 4) + keep + reserve + ret, "unsupported MIR array storage")
reject(alloc + keep + reservation(host=114) + ret, "unexpected MIR cleanup word")
reject(alloc + keep + reservation(capacity=3) + ret, "unexpected MIR cleanup word")
reject(alloc + keep + reserve + ret[:-4] + struct.pack("<I", 2), "wrong MIR lane builder return")

# Forwarding a borrowed argument instead would leak the owned call result.
body = struct.pack("<IIBBI", 1, 3, 2, 1, 4)
assert data.count(body) == 1
reject(struct.pack("<IIBBI", 1, 3, 2, 1, 0), "wrong retained MIR return")
reject(struct.pack("<IIBBI", 1, 0, 2, 1, 4), "managed MIR call signature mismatch")
