"""Check linked DWARF from independent archive selections."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys


def run(*command):
    return subprocess.check_output(command, text=True, env={**os.environ, "LC_ALL": "C"})


root = Path(sys.argv[1])
arch = sys.argv[2]
group = root / "debug-group.o"
deps = root / "debug-deps.o"
twice = root / "debug-twice.o"
callback = root / "debug-callback.o"
clock = root / "debug-clock.o"
inline = root / "debug-inline.o"
copy = root / "debug-copy.o"
image = root / "debug-linked"
linker = shutil.which("ld.lld")
if not linker:
    lib = Path(run("rustc", "--print", "target-libdir").strip())
    linker = lib.parent / "bin" / "gcc-ld" / "ld.lld"
run(linker, "--entry=weighted_total", deps, group, twice, callback, clock, inline, copy, "-o", image)
symbols = {}
for row in run("readelf", "-Ws", image).splitlines():
    fields = row.split()
    if len(fields) >= 8 and fields[3] == "FUNC":
        symbols[fields[7]] = int(fields[1], 16)

# The group starts at a nonzero offset in each merged debug section.
def expect(pc, name, source, line):
    actual = run("addr2line", "-f", "-e", image, hex(pc)).splitlines()
    assert actual[0] == name and actual[1].endswith(f"{source}.coil:{line}"), actual


for name, source, line in [
    ("combined", "dependencies", 23),
    ("weighted_total", "group", 18),
    ("weighted_pick", "group", 10),
    ("bump_base", "group", 5),
]:
    expect(symbols[name], name, source, line)

# Check the actual opcode address after call layout, including the x86
# displacement bias and the first instruction of a RISC-V call pair.
relocations = run("readelf", "-Wr", group)
for callee, line in [("bump_base", 18), ("weighted_pick", 19)]:
    hit = re.search(rf"^([0-9a-f]+)\s+.*\s{callee} [+-]", relocations, re.M)
    assert hit, relocations
    offset = int(hit[1], 16) - int(arch == "x86_64")
    expect(symbols["weighted_total"] + offset, "weighted_total", "group", line)
# Repeated imports need distinct rows even after optimizing the caller.
assert run("readelf", "-x", ".text", twice) == run(
    "readelf", "-x", ".text", root / "plain-twice.o"
)
for obj, target, caller, source, lines in [
    (clock, "bump_base", "read_elapsed", "clock_calls", [6, 7, 8]),
    (copy, "move_range", "move_twice", "raw", [48, 49]),
    (twice, "shared_leaf", "twice", "dependencies", [28, 29]),
    (callback, "invoke_capture", "apply_twice", "captures", [5, 6]),
]:
    imports = run("readelf", "-Wr", obj)
    hits = re.findall(rf"^([0-9a-f]+)\s+.*\s{target} [+-]", imports, re.M)
    assert len(hits) == len(lines), imports
    for hit, line in zip(hits, lines):
        offset = int(hit, 16) - int(arch == "x86_64")
        expect(symbols[caller] + offset, caller, source, line)


# Address materialization and calls share a source map. Only the first
# instruction of each GOT pair starts a new row.
statics = root / "statics.o"
assert run("readelf", "-x", ".text", statics) == run(
    "readelf", "-x", ".text", root / "plain-statics.o"
)
rows = {
    int(pc, 0): int(line)
    for line, pc in re.findall(
        r"statics\.coil\s+(\d+)\s+(\S+)\s+x", run("readelf", "-wL", statics)
    )
}
accesses = []
for offset, kind, symbol in re.findall(
    r"^([0-9a-f]+)\s+\S+\s+(\S+)\s+\S+\s+(shared_counter|shared_enabled|shared_scale|labs) [+-]",
    run("readelf", "-Wr", statics), re.M,
):
    if kind == "R_AARCH64_LD64_GOT_LO12_NC":
        continue
    pc = int(offset, 16)
    if arch == "x86_64":
        pc -= 1 if symbol == "labs" else 3
    accesses.append((symbol, rows[pc]))
assert accesses == [
    ("shared_counter", 11), ("shared_counter", 11), ("shared_counter", 12),
    ("shared_counter", 39), ("shared_scale", 17), ("shared_scale", 18),
    ("shared_enabled", 24), ("shared_enabled", 24), ("shared_enabled", 25),
    ("shared_counter", 34), ("labs", 34),
], accesses
print(f"{arch} linked DWARF and static access source lines passed")
