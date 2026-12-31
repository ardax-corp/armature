"""Measure the optimized sixteen-test fixture on three Linux targets."""
from pathlib import Path
import subprocess
import sys
import tempfile

import unicorn as u

from elf_functions import functions

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tests"))
from linked import MASK, STOP, TOP, arm, prepare, registers, rv, x86

HOST = "target/archive-build/debug/armature-inprocess"
NAME = "typed_if_chain"
BASE = 0x10000
THIRD = {"x86_64": x86.UC_X86_REG_RDX, "aarch64": arm.UC_ARM64_REG_X2,
         "riscv64": rv.UC_RISCV_REG_A2}
# One hit per arm in source order, then four misses. a = 17 and b = 11.
CASES = [(11, 17), (-101, 11), (704, 704), (0, 20), (4237, 17), (7099, 11),
         (-4096, -4096), (55, 77), (33, 17), (2**63 - 1, 108), (-77, 109),
         (1024, 112), (-2, 113), (99999, 114), (79, 115), (-200, 116),
         (-2**63, 11), (1, 11), (700, 11), (100000, 11)]


def measure(arch, obj):
    cpu, x, y, result, sp, pc, machine = registers(arch)
    code = functions(obj, machine)[NAME]
    cpu.mem_map(TOP - 8192, 16384)
    cpu.mem_map(BASE, 65536)
    cpu.mem_write(BASE, code)
    trace = []
    cpu.hook_add(u.UC_HOOK_CODE, lambda c, addr, size, data: trace.append(addr))
    counts = []
    for key, expected in CASES:
        prepare(cpu, arch, sp)
        cpu.reg_write(x, key & MASK)
        cpu.reg_write(y, 17)
        cpu.reg_write(THIRD[arch], 11)
        trace.clear()
        cpu.emu_start(BASE, STOP, count=5000)
        if cpu.reg_read(pc) != STOP or cpu.reg_read(result) != expected & MASK:
            raise RuntimeError(f"{arch} failed on {key}")
        counts.append(len(trace))
    return len(code), counts[0], sum(counts) / len(counts), max(counts)


with tempfile.TemporaryDirectory(dir="target") as work:
    obj = Path(work) / "dispatch.o"
    print("target producer bytes first-hit mean max")
    for arch in THIRD:
        for name, options in [("linear", ["--typed"]),
                              ("balanced", ["--typed", "--balance-switches"])]:
            with obj.open("wb") as out:
                subprocess.run([HOST, sys.argv[1], NAME, arch, "--optimize", *options],
                               stdout=out, check=True)
            print(arch, name, *measure(arch, obj))
