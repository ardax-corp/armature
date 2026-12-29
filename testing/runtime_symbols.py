"""Resolve private fixture symbols from DWARF in the toolkit's ELF object."""
import re
import subprocess
import sys


def readelf(option):
    return subprocess.check_output(["readelf", option, sys.argv[1]], text=True)


info = readelf("--debug-dump=info")
relocations = readelf("-rW").split("Relocation section '.rela.debug_info'", 1)[1].split("\n\n", 1)[0]
for name in ("choose_text", "sign_text", "sign_text$own"):
    # Match the implementation, excluding the entry thunk.
    offset, = re.findall(
        rf"DW_AT_name\s+: retained::{re.escape(name)}\n(?:[^\n]*DW_AT_external[^\n]*\n)?"
        r"\s*<([0-9a-f]+)>\s+DW_AT_low_pc", info)
    symbol, = re.findall(
        rf"^0*{offset}\s+\w+\s+R_X86_64_64\s+0+\s+(coil_impl_[0-9]+) \+ 0$",
        relocations, re.M)
    print(symbol)
