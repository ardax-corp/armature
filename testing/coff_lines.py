"""Cross-link two CodeView objects and resolve moved code through the PDB."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True)


root = Path(sys.argv[1]).resolve()
group = root / "group-platform.o"
data = group.read_bytes()
sections = {}
for i in range(struct.unpack_from("<H", data, 2)[0]):
    name, size, offset, reloc, count = struct.unpack_from("<8s8xIII4xH", data, 20 + i * 40)
    sections[name.rstrip(b"\0")] = (size, offset, reloc, count)
size, offset, reloc, count = sections[b".debug$S"]
assert data[offset:offset + 4] == bytes([4, 0, 0, 0])
assert count == 12  # procedure and line record for each of three functions
for i in range(6):
    site, symbol, kind, pair, target, second = struct.unpack_from("<IIHIIH", data, reloc + i * 20)
    assert (kind, second) == (11, 10) and symbol == target == i // 2
    assert pair == site + 4 and pair + 2 <= size

linker = shutil.which("lld-link")
if not linker:
    lib = Path(run("rustc", "--print", "target-libdir").strip())
    linker = lib.parent / "bin" / "gcc-ld" / "lld-link"
image, pdb = root / "group.exe", root / "group.pdb"
run(linker, "/machine:x64", "/nodefaultlib", "/entry:weighted_total", "/subsystem:console",
    "/debug:full", f"/pdb:{pdb}", f"/out:{image}", root / "deps-platform.o", group)
assert pdb.read_bytes().startswith(b"Microsoft C/C++ MSF 7.00")

# Inspect the actual linked call instructions, independent of the PDB.
pe = image.read_bytes()
header = struct.unpack_from("<I", pe, 60)[0]
opt = header + 24
entry, base = struct.unpack_from("<I4xQ", pe, opt + 16)
first = opt + struct.unpack_from("<H", pe, header + 20)[0]
name, rva, raw = struct.unpack_from("<8s4xI4xI", pe, first)
assert name.rstrip(b"\0") == b".text" and entry > rva
_, _, reloc, count = sections[b".text"]
assert count == 2
expected = {base + entry: ("weighted_total", 18, 13)}
for i, (line, column, callee, start) in enumerate([
        (18, 17, "bump_base", 5), (19, 12, "weighted_pick", 10)]):
    field, _, kind = struct.unpack_from("<IIH", data, reloc + 10 * i)
    assert kind == 4
    at = raw + entry - rva + field
    assert pe[at - 1] == 0xe8
    pc = base + entry + field - 1
    dest = pc + 5 + struct.unpack_from("<i", pe, at)[0]
    expected[pc] = ("weighted_total", line, column)
    expected[dest] = (callee, start, 5)

for suffix in [""] + [f"-{version}" for version in range(24, 13, -1)]:
    tool = shutil.which("llvm-symbolizer" + suffix)
    if tool:
        for pc, (name, line, column) in expected.items():
            result = run(tool, f"--obj={image}", hex(pc)).splitlines()
            assert result[0] == name, result
            assert result[1].endswith(f"group.coil:{line}:{column}"), result
        print("Windows PDB source locations verified against linked calls")
        break
else:
    print("COFF debug relocations and PDB link passed, skipping lookup without llvm-symbolizer")
