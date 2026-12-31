"""A borrowed field must return the exact alias produced by the share."""
from pathlib import Path
import re
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
command = ["target/armature-emit", "x86_64", "finish_buffer", section, "--coil-unwind", "panic"]
valid = subprocess.run(command, capture_output=True)
assert valid.returncode == 0 and valid.stdout.startswith(b"\x7fELF"), valid.stderr

# Locate ProductLoad, CowShare, Safepoint, Inc and Return without
# depending on the numbering of the compiler's SSA temporaries.
pattern = rb"\x0b.{12}\x0e.{8}\x00\xff{4}\x0f.{8}\x34.{8}\x00\x02\x01.{4}"
records = list(re.finditer(pattern, data, re.S))
assert len(records) == 1
start = records[0].start()
def word(offset):
    return struct.unpack_from("<I", data, start + offset)[0]

field, parent, share, alias = map(word, (1, 5, 14, 28))
assert [word(i) for i in (18, 32, 41, 48)] == [field, share, share, alias]
for offset, value in [
    (5, field), (14, parent), (18, parent), (23, 0),
    (28, field), (32, field), (41, alias), (48, share), (48, field),
]:
    bad = bytearray(data)
    struct.pack_into("<I", bad, start + offset, value)
    section.write_bytes(bad)
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and b"Err(" in run.stderr, (offset, run)
section.write_bytes(data)
