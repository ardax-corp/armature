"""Execute unrolled limb chains against independent Python integers."""
from itertools import product
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

BASE, DATA, STOP = 0x10000, 0x20000, 0x21000
CASES = list(product((40,), range(2), (1, 2, 4), range(2)))
CASES += [(40, 2, 1, 0), (40, 3, 1, 0), (41, 0, 2, 1), (41, 1, 2, 1)]
CASES += list(product((42,), range(2), (2,), (0, 1, 2, 3, 5)))


CASES += [(43, op, 2, 0) for op in range(16)] + [(44, 0, 2, 0)]


def wide_result(op, x, y):
    sign = 1 << 127
    a, b = (x ^ sign) - sign, (y ^ sign) - sign
    return (x + y, x - y, x * y, x & y, x | y, x ^ y,
            x == y, a < b, x < y, x != y, a <= b, x <= y,
            a > b, x > y, a >= b, x >= y)[op]


def escape_value(op, x, y, field):
    mask = (1 << 64) - 1
    sign = -1 if op else 1
    first = ((x & mask) + sign * (y & mask)) >> 64 & 1
    partial = (x >> 64) + sign * (y >> 64)
    second = ((partial & mask) + sign * first) >> 64 & 1
    return {0: first, 1: partial & mask, 2: partial >> 64 & 1,
            3: first, 5: second}[field]


def check(arch):
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        ptr, bit, out = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RAX
        sp, pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        ptr, bit, out = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1, arm.UC_ARM64_REG_X0
        sp, pc = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
    else:
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        ptr, bit, out = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_A0
        sp, pc = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "limbs"
        path.write_bytes(b"".join(struct.pack("<5Bq", case[0], 64, *case[1:], 0) for case in CASES))
        data = subprocess.check_output(["target/test-encode", arch, path])
    cpu.mem_map(BASE, 16384)
    cpu.mem_map(DATA, 8192)
    rng = random.Random(29)
    runs = pos = 0
    for i, (kind, op, limbs, field) in enumerate(CASES):
        incoming = 0 if kind == 42 else field
        start = BASE + 256 * i
        code = data[pos + 1:pos + 1 + data[pos]]
        pos += 1 + len(code)
        instructions = list(decoder.disasm(code, start))
        assert code and sum(ins.size for ins in instructions) == len(code), (arch, kind, op, code.hex())
        names = [ins.mnemonic for ins in instructions]
        if kind < 43 and op < 2:
            assert "cmp" not in names, (arch, names)
            if arch == "aarch64":
                assert ("adds", "subs")[op] in names
            if arch == "riscv64":
                assert "sltu" in names
        if kind == 43 and op < 2:
            if arch == "x86_64":
                assert ("adc", "sbb")[op] in names and "setb" not in names, names
            if arch == "aarch64":
                assert ("adcs", "sbcs")[op] in names and "cset" not in names, names
        if kind == 40 and limbs == 4 and not incoming:
            if arch == "x86_64":
                assert names.count(("adc", "sbb")[op]) == 3 and names.count("setb") == 1
            if arch == "aarch64":
                assert names.count(("adcs", "sbcs")[op]) == 3 and names.count("cset") == 1
        cpu.mem_write(start, code)
        size = 8 * limbs
        width = 8 * size
        mask = (1 << width) - 1
        edges = [0, 1, mask, mask - 1, 1 << (width - 1), (1 << 64) - 1]
        pairs = list(product(edges, repeat=2))
        pairs += [(rng.getrandbits(width), rng.getrandbits(width)) for _ in range(128)]
        for (x, y), carry in product(pairs, range(incoming + 1)):
            right = y.to_bytes(size, "little")
            cpu.mem_write(DATA, x.to_bytes(size, "little") + right + b"\xaa" * 8)
            cpu.reg_write(ptr, DATA)
            cpu.reg_write(bit, 7 if kind == 44 else carry)
            cpu.reg_write(sp, STOP - 8 if arch == "x86_64" else STOP)
            if arch == "x86_64":
                cpu.mem_write(STOP - 8, struct.pack("<Q", STOP))
            else:
                cpu.reg_write(arm.UC_ARM64_REG_LR if arch == "aarch64" else rv.UC_RISCV_REG_RA, STOP)
            cpu.emu_start(start, STOP, count=256)
            assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == STOP
            if kind >= 43:
                value = x + 7 * y if kind == 44 else wide_result(op, x, y)
                stored = (value & mask) if op < 6 else x
                result = stored >> 64 if op < 6 else int(value)
                assert cpu.mem_read(DATA, 32) == stored.to_bytes(16, "little") + right, (
                    arch, kind, op, x, y, names)
                assert cpu.reg_read(out) == result, (arch, kind, op, x, y, names)
                runs += 1
                continue
            if op == 3:
                x, y = ((v ^ (1 << 63)) - (1 << 63) for v in (x, y))
            exact = (x + y + carry, x - y - carry, x * y, x * y)[op]
            high = (exact >> width) & (1 if op < 2 else mask)
            assert cpu.mem_read(DATA, 2 * size) == (exact & mask).to_bytes(size, "little") + right, (
                arch, op, limbs, x, y, carry, names)
            assert cpu.reg_read(out) == high, (arch, op, limbs, x, y, carry, names)
            if kind == 42:
                length = 8 if field in (1, 3) else 4
                actual = int.from_bytes(cpu.mem_read(DATA + 32, length), "little")
                assert actual == escape_value(op, x, y, field), (arch, op, field, x, y, names)
            runs += 1
    assert pos == len(data)
    print(arch, runs, "limb arithmetic checks passed")


for target in ("x86_64", "aarch64", "riscv64"):
    check(target)
