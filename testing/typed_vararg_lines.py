"""Match variadic source rows to the call instructions, including protected calls."""
from pathlib import Path
import re
import subprocess
import sys

from elf_functions import check_callbacks, functions


arch, group, obj = sys.argv[1:]
machine = {"x86_64": 62, "aarch64": 183, "riscv64": 243}[arch.split("+")[0]]
caller, lines, direct = {
    "varargs": ("var_indirect", [11, 41, 21, 31], {11: "var_probe", 21: "var_count", 31: "var_count"}),
    "managed_varargs": ("managed_indirect", [11, 21, 31, 41],
                        {11: "read_value", 21: "inspect_value", 31: "release_value"}),
    "vararg_unwind": ("run_both", [11, 41, 31], {11: "first_call", 31: "drop_ref"}),
}[group]


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


rows = re.findall(rf"{group}\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
assert [int(line) for line, _ in rows] == lines, (arch, group, rows)
pcs = {int(line): int(pc, 0) for line, pc in rows}
starts = {fields[-1]: int(fields[1], 16)
          for fields in map(str.split, readelf("-Ws").splitlines())
          if len(fields) == 8 and fields[3] == "FUNC"}
check_callbacks(machine, functions(Path(obj), machine), starts, pcs, [(41, caller)])
relocs = {int(fields[0], 16) - (machine == 62): fields[4]
          for fields in map(str.split, readelf("-Wr").splitlines())
          if len(fields) >= 5 and fields[4] in direct.values()}
for line, name in direct.items():
    assert relocs.get(pcs[line]) == name, (arch, line, pcs, relocs)
# Exclude the JALR of a direct AUIPC/JALR pair on RV64.
if machine == 243:
    assert pcs[41] - 4 not in relocs, (pcs, relocs)
