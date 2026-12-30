"""Verify archive debug relocations, then match dSYM rows to linked calls."""
from pathlib import Path
import os
import re
import shutil
import struct
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, "LC_ALL": "C"})


obj = Path(sys.argv[1])
cpu = {"x86_64-macos": "x86_64", "aarch64-macos": "arm64"}[sys.argv[2]]
data = obj.read_bytes()
assert struct.unpack_from("<I", data, 32)[0] == 0x19  # LC_SEGMENT_64
sections = {}
for i in range(struct.unpack_from("<I", data, 96)[0]):
    name, segment, addr, size, offset, align, fixes, count, flags = struct.unpack_from(
        "<16s16s2Q5I", data, 104 + 80 * i)
    if segment.rstrip(b"\0") != b"__DWARF":
        continue
    assert flags == 0x02000000 and align == 0
    sites = []
    previous = size
    for j in range(count):
        site, kind = struct.unpack_from("<II", data, fixes + 8 * j)
        assert site + 8 <= previous and kind == 0x06000001
        sites.append(struct.unpack_from("<Q", data, offset + site)[0])
        previous = site
    sections[name.rstrip(b"\0")] = sites

# One relocation per function start and one extra for the compile unit.
starts = sections[b"__debug_line"]
assert len(starts) == 3 and starts[0] > starts[1] > starts[2] == 0
assert sections[b"__debug_info"] == starts + [0]
assert sections[b"__debug_abbrev"] == []

# Use a matching set of LLVM tools when available on the build host.
for suffix in [""] + [f"-{version}" for version in range(24, 13, -1)]:
    tools = [shutil.which(name + suffix) for name in ("llvm-dwarfdump", "llvm-objdump", "dsymutil")]
    if all(tools):
        break
else:
    print(cpu, "debug relocations passed, skipping dSYM check without LLVM tools")
    sys.exit(0)

dump, disassemble, dsym = tools
linker = shutil.which("ld64.lld")
if not linker:
    lib = Path(run("rustc", "--print", "target-libdir").strip())
    linker = lib.parent / "bin" / "gcc-ld" / "ld64.lld"
image = obj.with_suffix(".linked")
debug = obj.with_suffix(".dwarf")
run(dump, "--verify", obj)
run(linker, "-arch", cpu, "-platform_version", "macos", "11.0", "11.0",
    "-e", "_weighted_total", "-o", image, obj)
run(dsym, "--flat", image, "-o", debug)
run(dump, "--verify", debug)
info = run(dump, "--debug-info", debug)
for name in ("group.coil", "weighted_total", "bump_base", "weighted_pick"):
    assert name in info, info
rows = {}
for row in run(dump, "--debug-line", debug).splitlines():
    if row.startswith("0x") and "end_sequence" not in row:
        pc, line, column = row.split()[:3]
        rows[int(pc, 16)] = (int(line), int(column))
calls = {}
for line in run(disassemble, "-d", image).splitlines():
    match = re.match(r"^\s*([\da-f]+):.*\b(?:callq?|bl)\s+.*<_(bump_base|weighted_pick)>", line)
    if match:
        calls[match[2]] = rows[int(match[1], 16)]
assert calls == {"bump_base": (18, 17), "weighted_pick": (19, 12)}, calls
print(cpu, "Mach-O source locations verified against linked calls")
