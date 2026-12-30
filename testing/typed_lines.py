"""Check typed source keys against final ELF instructions and relocations."""
from pathlib import Path
import re
import subprocess
import sys

from elf_functions import functions


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


arch, plain, obj = sys.argv[1:]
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
