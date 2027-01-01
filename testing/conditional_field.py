"""A conditional byte patch must reload exactly the field made unique."""
from pathlib import Path
import re
import struct
import subprocess
import sys

section = Path(sys.argv[1])
command = ["target/armature-emit", "x86_64", sys.argv[2], section, "--coil-unwind", "panic"]
data = section.read_bytes()
# CowShare, Safepoint, mask to one byte, ProductLoad and StoreIndex.
pattern = rb"\x0e.{8}\x01.{4}\x0f.{8}\x00.{12}\x03\x05\x00.{12}(\x0b.{12}\x37.{16})"
match, = re.finditer(pattern, data, re.S)
start = match.start(1)
vector, owner, slot = struct.unpack_from("<III", data, start + 1)
assert struct.unpack_from("<I", data, start + 18)[0] == vector
valid = subprocess.run(command, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")
try:
    for offset, value in [(5, vector), (9, slot + 1), (18, owner)]:
        bad = bytearray(data)
        struct.pack_into("<I", bad, start + offset, value)
        section.write_bytes(bad)
        run = subprocess.run(command, capture_output=True)
        assert run.returncode and not run.stdout and b"unexpected MIR cleanup word" in run.stderr, run
finally:
    section.write_bytes(data)
