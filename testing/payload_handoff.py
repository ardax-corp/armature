"""Check nested match lifetimes in the driver's selected division prepass."""
from pathlib import Path
import re
import struct
import subprocess
import sys

path = Path(sys.argv[1])
data = path.read_bytes()
assert data[:5] == b"CNMIR" and data[5] == 35
# Skip inline source records, which also contain arbitrary byte patterns.
offset = 10
for _ in range(struct.unpack_from("<I", data, 6)[0]):
    offset += 4 + struct.unpack_from("<I", data, offset)[0] + 17

# Format 35 encodes rc.inc and rc.dec as tag, token, source, flags.
handoff, = re.compile(rb"\x34.{8}\x00\x35.{8}\x00", re.S).finditer(data, offset)
_, _, child, _, _, _, parent, _ = struct.unpack("<BIIBBIIB", handoff.group())
assert child != parent
invalid = path.with_suffix(".bad.cnmir")
for field, source, message in [
    (5, parent, b"duplicate MIR match owner"),
    (15, child, b"inactive MIR element"),
]:
    changed = bytearray(data)
    struct.pack_into("<I", changed, handoff.start() + field, source)
    invalid.write_bytes(changed)
    check = subprocess.run([
        "target/armature-emit", "x86_64", "armature::wide_div::needs_loop", invalid,
        "--coil-unwind", "panic", "--defer", "queue_cleanup",
    ], capture_output=True)
    assert check.returncode and not check.stdout and message in check.stderr, check.stderr
