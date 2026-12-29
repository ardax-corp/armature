"""Decode and execute both outcomes of near and far comparison branches."""
from itertools import product
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86


def check(arch):
    if arch == "riscv64":
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        lhs, rhs, pc = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_PC
        limit, site = 4096, 0
        names = ("beq", "bne", "blt", "bge", "bltu", "bgeu")
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        lhs, rhs, pc = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1, arm.UC_ARM64_REG_PC
        limit, site = 1048576, 4
        names = ("b.eq", "b.ne", "b.lt", "b.ge", "b.lo", "b.hs")
    else:
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        lhs, rhs, pc = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RIP
        limit, site = 1 << 31, 5  # three-byte CMP and two-byte Jcc prefix
        names = ("je", "jne", "jl", "jge", "jb", "jae")
    distances = [-32, 32]
    if arch != "x86_64":
        distances += [-limit - 4, -limit, limit - 4, limit]
    cases = list(product((32, 64), (7, 8, 9), (0, 1), distances))
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "conditions"
        path.write_bytes(b"".join(struct.pack("<5Bq", 32, w, op, inv, 0, d)
                                  for w, op, inv, d in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])
    cpu.mem_map(0x10000, 0x300000)
    pos = 0
    for i, (w, op, inv, d) in enumerate(cases):
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += length + 1
        # Keep destinations clear of other translated test sequences.
        start = 0x180000 + i * 48
        far = not -limit <= d < limit
        expected = [] if arch == "riscv64" else ["cmp"]
        expected.append(names[(op - 7) * 2 + (inv ^ far)])
        if far:
            expected.append("j" if arch == "riscv64" else "b")
        actual = [ins.mnemonic for ins in decoder.disasm(code, start)]
        assert actual == expected, (arch, w, op, inv, d, actual, expected)
        cpu.mem_write(start, code)
        mask, sign = (1 << w) - 1, 1 << (w - 1)
        for a, b in product((0, 1, sign, sign - 1, mask), repeat=2):
            # Poison the high bits where I32 does not require extension.
            if arch == "riscv64":
                cpu.reg_write(lhs, (a ^ sign) - sign)
                cpu.reg_write(rhs, (b ^ sign) - sign)
            else:
                cpu.reg_write(lhs, a | (0x123400000000 if w == 32 else 0))
                cpu.reg_write(rhs, b)
            take = (a == b, (a ^ sign) < (b ^ sign), a < b)[op - 7] ^ inv
            end = start + (site + d if take else length)
            cpu.emu_start(start, end, count=3)
            assert cpu.reg_read(pc) == end, (
                arch, w, a, b, d, code.hex(), hex(cpu.reg_read(pc)), hex(start), hex(end))
    assert pos == len(data)
    print(arch, len(cases) * 25, "conditional executions passed")


for target in ("x86_64", "aarch64", "riscv64"):
    check(target)
