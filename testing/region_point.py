"""Region instances require the exact placement table from format 35."""
from pathlib import Path
import struct
import subprocess
import sys

emitter, root = sys.argv[1:]
work = Path(root)
archive = work / "point.cnmir"
args = [emitter, "x86_64", "point$region,point_value"]
panic = ["--coil-unwind", "product_bail"]
plain = subprocess.run([*args, archive, *panic], capture_output=True)
assert plain.returncode and not plain.stdout and b"region constructor requires cleanup" in plain.stderr, plain.stderr

data = archive.read_bytes()
assert data.startswith(b"CNMIR\x23")
end = data.index(b"point_value") - 4
# Allocation result 2 is the only marked ID. The following tables, pad
# and pair-body marker must stay unchanged as we vary the set.
suffix = bytes(15) + struct.pack("<I", 0xffffffff)
tail = struct.pack("<II", 1, 2) + suffix
assert data[:end].endswith(tail)
path = work / "bad-point.cnmir"
for ids in ((), (1,), (2, 2), (2, 4)):
    table = struct.pack("<I", len(ids)) + b"".join(struct.pack("<I", i) for i in ids)
    path.write_bytes(data[:end - len(tail)] + table + suffix + data[end:])
    run = subprocess.run([*args, path, *panic, "--defer", "queue_cleanup"],
                         capture_output=True)
    assert run.returncode and not run.stdout and b"region allocation" in run.stderr, (ids, run.stderr)
