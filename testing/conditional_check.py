"""Decode and execute both outcomes of near and far comparison branches."""
from itertools import product
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86


def compare(op, a, b, sign):
    # Convert the specified low word to a Python signed integer.
    x, y = (a ^ sign) - sign, (b ^ sign) - sign
    return (a == b, x < y, a < b, a != b, x <= y, a <= b,
            x > y, a > b, x >= y, a >= b)[op - 7]


def check(arch):
    if arch == "riscv64":
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        lhs, rhs, pc = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_PC
        limit, site = 4096, 0
        names = ("beq", "bne", "blt", "bge", "bltu", "bgeu")
        indices = (0, 2, 4, 1, 3, 5, 2, 4, 3, 5)
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        lhs, rhs, pc = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1, arm.UC_ARM64_REG_PC
        limit, site = 1048576, 4
        names = ("b.eq", "b.ne", "b.lt", "b.ge", "b.lo", "b.hs", "b.le", "b.gt", "b.ls", "b.hi")
    else:
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        lhs, rhs, pc = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RIP
        limit, site = 1 << 31, 5  # three-byte CMP (two for I32) and two-byte Jcc prefix
        names = ("je", "jne", "jl", "jge", "jb", "jae", "jle", "jg", "jbe", "ja")
    if arch != "riscv64":
        indices = (0, 2, 4, 1, 6, 8, 7, 9, 3, 5)
    distances = [-32, 32]
    if arch != "x86_64":
        distances += [-limit - 4, -limit, limit - 4, limit]
    cases = list(product((32, 64), range(7, 17), (0, 1), distances))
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
        expected.append(names[indices[op - 7] ^ inv ^ far])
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
            take = compare(op, a, b, sign) ^ inv
            field = site - (arch == "x86_64" and w == 32)
            end = start + (field + d if take else length)
            cpu.emu_start(start, end, count=3)
            assert cpu.reg_read(pc) == end, (
                arch, w, a, b, d, code.hex(), hex(cpu.reg_read(pc)), hex(start), hex(end))
    assert pos == len(data)
    print(arch, len(cases) * 25, "conditional executions passed")
    check_functions(arch, cpu, lhs, rhs, pc)
    check_booleans(arch, cpu, lhs, rhs, pc)


def check_booleans(arch, cpu, lhs, rhs, pc):
    cases = list(product((32, 64), (4, 5, 6)))
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "booleans"
        path.write_bytes(b"".join(struct.pack("<5Bq", 38, w, op, 0, 0, 0) for w, op in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])
    stop, stack, ptr = 0x300000, 0x2f0000, 0x200000
    pos = runs = 0
    for i, (w, op) in enumerate(cases):
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += length + 1
        assert length, (arch, w, op)
        start = 0x100000 + 256 * i
        cpu.mem_write(start, code)
        for x, byte, flag in product((0, 1, -1, 1 << 32, 1 << (w - 1)), (0, 1, 2, 255), (0, 1)):
            word = x & ((1 << w) - 1)
            cpu.mem_write(ptr, bytes([77, byte, 99, 55, 33, 22]))
            cpu.reg_write(rhs, ptr)
            if arch == "riscv64":
                sign = 1 << (w - 1)
                cpu.reg_write(lhs, (word ^ sign) - sign)
                cpu.reg_write(rv.UC_RISCV_REG_A2, flag)
                cpu.reg_write(rv.UC_RISCV_REG_RA, stop)
                result = lhs
            else:
                cpu.reg_write(lhs, word | (0x123400000000 if w == 32 else 0))
                if arch == "x86_64":
                    cpu.reg_write(x86.UC_X86_REG_RSP, stack)
                    cpu.mem_write(stack, struct.pack("<Q", stop))
                    cpu.reg_write(x86.UC_X86_REG_RDX, flag | (1 << 42))
                    result = x86.UC_X86_REG_RAX
                else:
                    cpu.reg_write(arm.UC_ARM64_REG_X2, flag | (1 << 42))
                    cpu.reg_write(arm.UC_ARM64_REG_LR, stop)
                    result = lhs
            a, b = bool(word), bool(byte)
            stored = (a & b, a | b, a ^ b)[op - 4]
            expected = 2 if (not stored) ^ flag else int(stored)
            cpu.emu_start(start, stop, count=64)
            assert cpu.reg_read(pc) == stop and cpu.reg_read(result) & 0xffffffff == expected, (
                arch, w, op, x, byte, flag, code.hex())
            assert cpu.mem_read(ptr, 6) == bytes([77, byte, stored, 55, 33, 22])
            runs += 1
    assert pos == len(data)
    print(arch, runs, "boolean executions passed")


def check_functions(arch, cpu, lhs, rhs, pc):
    # Compile typed functions and graphs, exercising both register and literal
    # comparisons. Distinct addresses keep Unicorn's translation cache valid.
    cases = []
    for w, op, swap in product((32, 64), range(7, 17), (0, 1)):
        cases.append((33, w, op, swap, 0, 0))
        for n in (0, 1, -1, 2047, -2048, 4096, -4096, 1 << 31, -(1 << 63)):
            cases.append((31, w, op, swap, 0, n))
            for invert in (0, 1):
                cases.append((34, w, op, swap, invert, n))
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "comparisons"
        path.write_bytes(b"".join(struct.pack("<5Bq", *case) for case in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])
    stop, stack = 0x300000, 0x2f0000
    pos = runs = 0
    for i, (kind, w, op, swap, invert, n) in enumerate(cases):
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += length + 1
        assert 0 < length < 128, (arch, cases[i], length)
        start = 0x30000 + 128 * i
        cpu.mem_write(start, code)
        mask, sign = (1 << w) - 1, 1 << (w - 1)
        values = {0, 1, sign, sign - 1, mask, n & mask, (n + 1) & mask, (n - 1) & mask}
        for a, b in product(values, values if kind == 33 else (n & mask,)):
            if arch == "riscv64":
                cpu.reg_write(rv.UC_RISCV_REG_RA, stop)
                cpu.reg_write(lhs, (a ^ sign) - sign)
                cpu.reg_write(rhs, (b ^ sign) - sign)
                result = lhs
            else:
                cpu.reg_write(lhs, a | (0x123400000000 if w == 32 else 0))
                cpu.reg_write(rhs, b)
                if arch == "x86_64":
                    cpu.reg_write(x86.UC_X86_REG_RSP, stack)
                    cpu.mem_write(stack, struct.pack("<Q", stop))
                    result = x86.UC_X86_REG_RAX
                else:
                    cpu.reg_write(arm.UC_ARM64_REG_LR, stop)
                    result = lhs
            expected = compare(op, b, a, sign) if swap else compare(op, a, b, sign)
            cpu.emu_start(start, stop, count=32)
            actual = cpu.reg_read(result)
            assert cpu.reg_read(pc) == stop and actual == (expected ^ invert), (
                arch, cases[i], a, b, actual, code.hex())
            runs += 1
    assert pos == len(data)
    print(arch, runs, "comparison function executions passed")


for target in ("x86_64", "aarch64", "riscv64"):
    check(target)
