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


def reject(before, after, renamed=None, reason=None):
    assert data.count(before) == 1
    section.write_bytes(data.replace(before, after))
    args = command.copy()
    args[2] = (renamed or name) + ",Vec::with_capacity$ptr"
    run = subprocess.run(args, capture_output=True)
    assert run.returncode and not run.stdout, run
    if reason:
        assert reason.encode() in run.stderr, run


for key in ("$insT$", "$ins$$", "$inst:"):
    bad = name.replace("$inst$", key)
    reject(name.encode(), bad.encode(), bad)
for path in ("ir:s", "ir::", "ir$z", "ir.."):
    bad = name[:-4] + path
    reject(name.encode(), bad.encode(), bad)


def change(fmt, old, new, reason=None):
    reject(struct.pack("<" + fmt, *old), struct.pack("<" + fmt, *new), reason=reason)


# Only share a parameter or the immediately preceding indexed result.
change("BIIBI", (14, 6, 0, 0, 0xffffffff), (14, 6, 5, 0, 0xffffffff))
change("BIIBI", (14, 17, 15, 0, 0xffffffff), (14, 17, 0, 0, 0xffffffff))
change("BIIBI", (14, 17, 15, 0, 0xffffffff), (14, 17, 15, 1, 0xffffffff))
change("BII", (15, 18, 17), (15, 18, 15))
change("BIIB", (52, 34, 17, 0), (52, 34, 15, 0))
for item in (0, 15, 17, 24):
    change("BIII", (60, 19, 24, 18), (60, 19, 24, item))
change("BIII", (60, 8, 5, 7), (17, 8, 5, 7))

# Only the retained share may outlive the consuming head argument.
section = Path(sys.argv[2])
data = section.read_bytes()
name += "$own"
command[2] = name + ",Vec::with_capacity$ptr"
command[3] = section
assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")
change("BIII", (34, 46, 0, 45), (34, 46, 1, 45))
change("BIIB", (53, 28, 0, 0), (53, 28, 1, 0))
change("BIIB", (53, 34, 1, 0), (53, 34, 0, 0))
change("BIIBI", (14, 6, 0, 0, 0xffffffff), (14, 6, 1, 0, 0xffffffff),
       "invalid MIR shared input release")
change("BII", (10, 10, 1), (10, 10, 0), "use after MIR shared input release")
change("BIIIB", (9, 15, 1, 12, 1), (9, 15, 0, 12, 1),
       "use after MIR shared input release")
