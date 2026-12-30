"""A shared append must retain and transfer the safepoint result."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
name = "coil::words::prepend$inst$armature::ir::Node"
command = ["target/armature-emit", "x86_64", name + ",Vec::with_capacity$ptr",
           section, "--coil-unwind", "panic", "--defer", "queue_cleanup"]
assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")


def reject(before, after, renamed=name):
    assert data.count(before) == 1
    section.write_bytes(data.replace(before, after))
    args = command.copy()
    args[2] = renamed + ",Vec::with_capacity$ptr"
    run = subprocess.run(args, capture_output=True)
    assert run.returncode and not run.stdout, run


for key in ("$insT$", "$ins$$", "$inst:"):
    bad = name.replace("$inst$", key)
    reject(name.encode(), bad.encode(), bad)
for path in ("ir:s", "ir::", "ir$z", "ir.."):
    bad = name[:-4] + path
    reject(name.encode(), bad.encode(), bad)


def change(fmt, old, new):
    reject(struct.pack("<" + fmt, *old), struct.pack("<" + fmt, *new))


# Only share a parameter or the immediately preceding indexed result.
change("BIIBI", (14, 6, 0, 0, 0xffffffff), (14, 6, 5, 0, 0xffffffff))
change("BIIBI", (14, 17, 15, 0, 0xffffffff), (14, 17, 0, 0, 0xffffffff))
change("BIIBI", (14, 17, 15, 0, 0xffffffff), (14, 17, 15, 1, 0xffffffff))
change("BII", (15, 18, 17), (15, 18, 15))
change("BIIB", (52, 34, 17, 0), (52, 34, 15, 0))
for item in (0, 15, 17, 24):
    change("BIII", (60, 19, 24, 18), (60, 19, 24, item))
change("BIII", (60, 8, 5, 7), (17, 8, 5, 7))
