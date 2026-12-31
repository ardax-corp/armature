"""Compare the same compact record functions with and without optimization."""
import os
from pathlib import Path
import re
import sys

from elf_functions import functions


def counts(arch, code):
    import capstone as cs

    isa, mode, sp = {
        "x86_64": (cs.CS_ARCH_X86, cs.CS_MODE_64, "rsp"),
        "aarch64": (cs.CS_ARCH_ARM64, cs.CS_MODE_ARM, "sp"),
        "riscv64": (cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64, "sp"),
    }[arch]
    instructions = list(cs.Cs(isa, mode).disasm(code, 0))
    assert sum(i.size for i in instructions) == len(code), "incomplete disassembly"
    # Includes frame adjustments. This is a static operand count, not
    # a measurement of executed loads, spills or frame size.
    references = sum(bool(re.search(rf"\b{sp}\b", i.op_str)) for i in instructions)
    return len(instructions), references


target, plain, optimized, *memory = sys.argv[1:]
arch = target.split("+")[0]
machine = {"x86_64": 62, "aarch64": 183, "riscv64": 243}[arch]
before, after = (functions(Path(path), machine) for path in (plain, optimized))
assert before.keys() == after.keys()
# Leave some room for scheduling changes while detecting a lost rewrite.
limits = {
    "x86_64": (40, 64, 64),
    "aarch64": (40, 72, 64),
    "riscv64": (72, 120, 100),
}
for name, limit in zip(("typed_swap32", "typed_gp32", "typed_fp32"), limits[arch]):
    a, b = before[name], after[name]
    line = f"{target} {name} bytes {len(a)} -> {len(b)}"
    if os.environ.get("ARMATURE_INSPECT_RECORDS") == "1":
        ai, ar = counts(arch, a)
        bi, br = counts(arch, b)
        line += f", instructions {ai} -> {bi}, explicit SP references {ar} -> {br}"
    print(line)
    assert 0 < len(b) <= min(len(a), limit), f"{line}, budget {limit} bytes"

# Only inspect the memory fixture when requested. Its loops can trade
# instruction count for fewer accesses, so don't assume a size ordering.
if memory and os.environ.get("ARMATURE_INSPECT_RECORDS") == "1":
    before, after = (functions(Path(path), machine) for path in memory)
    for name in ("typed_prefix", "typed_fields"):
        a, b = before[name], after[name]
        ai, ar = counts(arch, a)
        bi, br = counts(arch, b)
        print(f"{target} {name} bytes {len(a)} -> {len(b)}, instructions {ai} -> {bi}, "
              f"explicit SP references {ar} -> {br}")
