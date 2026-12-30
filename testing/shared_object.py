"""Reject ownership mismatches before emitting a shared-input constructor."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = "armature::graph::Block::new,Vec::new$ptr"
command = ["target/armature-emit", "x86_64", names, section, "--coil-unwind", "panic"]
cleanup = ["--defer", "queue_cleanup"]
valid = subprocess.run(command + cleanup, capture_output=True)
assert valid.returncode == 0, valid.stderr
assert valid.stdout.startswith(b"\x7fELF")
missing = subprocess.run(command, capture_output=True)
assert missing.returncode and not missing.stdout


def reject(fmt, before, after, message):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1, before
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command + cleanup, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


# Sharing is required. The safepoint and home must name the returned
# handle even when a pinned input was copied.
reject("BIIBIBII", (14, 1, 0, 0, 0xffffffff, 15, 2, 1),
       (14, 1, 0, 0, 0xffffffff, 15, 2, 0), "unexpected MIR cleanup word")
reject("BBBII", (6, 2, 0, 12, 1), (6, 2, 0, 12, 0), "unexpected MIR cleanup word")
# The unit has no payload or tracing bits. The next opcode must
# explicitly allocate the parent before any field can be written.
unit = (16, 4, 2, 0, 0, 0, 16, 6)
reject("BIBIIIBI", unit, (16, 4, 2, 0, 1, 0, 16, 6), "unexpected MIR cleanup word")
reject("BIBIIIBI", unit, (16, 4, 2, 0, 0, 0, 8, 6), "unexpected MIR tag")
# Do not move a counted child into a field and release it afterwards.
for old, new in [
    ((13, 8, 6, 2, 0), (13, 8, 6, 0, 0)),
    ((13, 9, 6, 3, 1), (62, 9, 6, 3, 1)),
    ((13, 10, 6, 4, 2), (13, 10, 6, 3, 2)),
]:
    reject("BIIII", old, new, "invalid MIR child field ownership")
# The cleanup suffix releases the share and the child exactly once.
reject("BIIB", (53, 15, 1, 0), (53, 15, 0, 0), "unexpected MIR cleanup word")
reject("BIIB", (53, 16, 3, 0), (53, 16, 1, 0), "unexpected MIR cleanup word")
reject("BIIB", (52, 17, 10, 0), (52, 17, 9, 0), "unexpected MIR cleanup word")
section.write_bytes(data)

# The consuming twin must release precisely the incoming owner after
# retaining the share. Neither the old input nor a child can be returned.
section = Path(sys.argv[2])
data = section.read_bytes()
command[2] = "armature::graph::Block::new$own,Vec::new$ptr"
command[3] = section
valid = subprocess.run(command + cleanup, capture_output=True)
assert valid.returncode == 0 and valid.stdout.startswith(b"\x7fELF"), valid.stderr
reject("BIIB", (53, 14, 0, 0), (53, 14, 1, 0), "unexpected MIR cleanup word")
reject("BIIB", (53, 16, 1, 0), (53, 16, 0, 0), "unexpected MIR cleanup word")
for wrong in (0, 3):
    reject("BBIBI", (2, 1, 6, 0, 0), (2, 1, wrong, 0, 0), "wrong shared MIR constructor result")
section.write_bytes(data)

# A child cannot borrow the consumed argument after its release.
release = struct.pack("<BIIB", 53, 14, 0, 0)
call = data.index(release) + len(release)
assert data[call] == 8 and data[call + 14:call + 18] == bytes(4)
section.write_bytes(data[:call + 14] + struct.pack("<II", 1, 0) + data[call + 18:])
run = subprocess.run(command + cleanup, capture_output=True)
assert run.returncode and not run.stdout and b"invalid MIR shared constructor call" in run.stderr, run
section.write_bytes(data)
