"""Check typed source keys against final ELF instructions and relocations."""
from pathlib import Path
import re
import subprocess
import sys

from elf_functions import functions


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


arch, plain, obj, ffi_plain, ffi_debug = sys.argv[1:]
machine, trap = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch.split("+")[0]]
code = functions(Path(obj), machine)
assert code == functions(Path(plain), machine)
symbols = {fields[-1]: int(fields[1], 16)
           for fields in map(str.split, readelf("-Ws").splitlines())
           if len(fields) == 8 and fields[3] == "FUNC"}
expected = {10: symbols["typed_choose"], 18: symbols["typed_checked"]}
expected[20] = expected[18] + code["typed_checked"].index(bytes.fromhex(trap))
calls = {"typed_single": 11, "typed_wide": 12, "typed_less": 19}
for fields in map(str.split, readelf("-Wr").splitlines()):
    if len(fields) >= 5 and fields[4] in calls:
        expected[calls[fields[4]]] = int(fields[0], 16) - (machine == 62)
assert len(expected) == 6, expected
rows = re.findall(r"typed\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
actual = [(int(line), int(pc, 0)) for line, pc in rows]
assert actual == sorted(expected.items(), key=lambda row: row[1]), (actual, expected)

# Compare mixed-bank and integer-only callback rows to their actual
# instruction encodings. Direct calls still use linker relocations.
obj = ffi_debug
code = functions(Path(obj), machine)
assert code == functions(Path(ffi_plain), machine)
starts = {fields[-1]: int(fields[1], 16)
          for fields in map(str.split, readelf("-Ws").splitlines())
          if len(fields) == 8 and fields[3] == "FUNC"}
rows = re.findall(r"ffi\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
assert [int(line) for line, _ in rows] == [9, 10, 12, 13], rows
pcs = {int(line): int(pc, 0) for line, pc in rows}
for line, name in [(10, "typed_relay"), (13, "typed_notify")]:
    at = pcs[line] - starts[name]
    assert 0 <= at < len(code[name])
    insn = code[name][at:at + 4]
    if machine == 62:  # REX + CALL r64
        assert insn[0] in (0x40, 0x41) and insn[1] == 0xff and insn[2] & 0xf8 == 0xd0
    elif machine == 183:  # BLR Xn
        assert int.from_bytes(insn, "little") & 0xfffffc1f == 0xd63f0000
    else:  # JALR ra, 0(rs1)
        assert int.from_bytes(insn, "little") & 0xfff07fff == 0xe7
