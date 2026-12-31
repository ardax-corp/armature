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


CASES += [(43, op, 2, 0) for op in range(34)] + [(44, 0, 2, 0)]
DISTANCES = (0, 1, 63, 64, 65, 127, 128, 255)
CASES += list(product((45,), range(16, 21), (2,), DISTANCES))


CASES += [(46, op, 2, 0) for op in range(3)]
CASES += [(47, op, 2, 0) for op in range(2)]
# Unsigned, signed positive and signed negative literal divisors.
POWERS = list(product((46,), (0, 1, 3), (2,), range(1, 130)))
CASES += POWERS


def division(x, y, signed):
    mask = (1 << 128) - 1
    if y == 0:
        return mask, x
    if signed:
        sign = 1 << 127
        x, y = (v - (1 << 128) if v >= sign else v for v in (x, y))
    q = abs(x) // abs(y)
    if (x < 0) != (y < 0):
        q = -q
    return q & mask, (x - q * y) & mask


def wide_result(op, x, y):
    sign = 1 << 127
    a, b = (x ^ sign) - sign, (y ^ sign) - sign
    if 16 <= op <= 20:
        n = y % 128
        doubled = (x << 128) | x
        return (x << n, a >> n, x >> n, doubled >> (128 - n), doubled >> n)[op - 16]
    if 21 <= op <= 24:
        return (int.from_bytes(x.to_bytes(16, "little"), "big"), 128 - x.bit_length(),
                (x & -x).bit_length() - 1 if x else 128, x.bit_count())[op - 21]
    if op in (30, 31):
        return (a * b if op == 30 else x * y) >> 128
    if op == 29:
        return int(x != 0)
    if op >= 25:
        width = 32 if op < 27 else 64
        return int.from_bytes(x.to_bytes(16, "little")[:width // 8], "little", signed=op % 2 == 0)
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
    cpu.mem_map(BASE, DATA - BASE)
    cpu.mem_map(DATA, 8192)
    cpu.mem_map(0x40000, 3 * 4096)
    cpu.mem_map(0x50000, (len(POWERS) * 512 + 4095) & ~4095)
    rng = random.Random(29)
    runs = pos = 0
    for i, (kind, op, limbs, field) in enumerate(CASES):
        incoming = field if kind in (40, 41) else 0
        start = BASE + 512 * i
        header = 2 if kind >= 43 else 1
        length = int.from_bytes(data[pos:pos + header], "little")
        literal = kind == 46 and field != 0
        if literal:
            start = 0x50000 + (i - (len(CASES) - len(POWERS))) * 512
            assert 0 < length <= 512, (arch, op, field, length)
        elif kind == 46:
            start = 0x40000 + op * 4096
            assert 0 < length <= 4096, (arch, kind, op, length)
        else:
            assert 0 < length <= 512 and start + length < DATA, (arch, kind, op, length)
        pos += header
        code = data[pos:pos + length]
        pos += length
        instructions = list(decoder.disasm(code, start))
        assert code and sum(ins.size for ins in instructions) == len(code), (arch, kind, op, code.hex())
        names = [ins.mnemonic for ins in instructions]
        if kind < 43 and op < 2:
            assert "cmp" not in names, (arch, names)
            if arch == "aarch64":
                assert ("adds", "subs")[op] in names
            if arch == "riscv64":
                assert "sltu" in names
        if kind in (43, 47) and op < 2:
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
        if literal:
            d = (1 << (field - 1)) & mask
            divisor = (-d if op == 3 else d) & mask
            around = [(s * d + offset) & mask for s in (-1, 1) for offset in (-1, 0, 1)]
            values = edges + around + [rng.getrandbits(width) for _ in range(12)]
            pairs = [(value, divisor) for value in values]
        else:
            pairs = list(product(edges, repeat=2))
            pairs += [(rng.getrandbits(width), rng.getrandbits(width)) for _ in range(128)]
            if kind == 46:
                pairs += [(rng.getrandbits(128), rng.getrandbits(n)) for n in range(129)]
                pairs += list(product(edges, (3, mask - 2, 1 << 64, (1 << 64) + 1)))
        if kind == 43 and op >= 30:
            # Exercise partial products with two carries, sign corrections
            # and both sides of the signed and unsigned overflow boundaries.
            points = [v + delta for n in (63, 64, 65, 126, 127)
                      for v in (1 << n, (1 << 128) - (1 << n))
                      for delta in (-1, 0, 1)]
            pairs += list(product(points, points + [2, mask - 1]))
            pairs += [(rng.getrandbits(128), rng.getrandbits(128)) for _ in range(512)]
        if kind == 43 and 16 <= op <= 20:
            pairs += list(product(edges, DISTANCES))
        if kind == 43 and 21 <= op <= 29:
            pairs += [(1 << n, 0) for n in range(128)]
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
            cpu.emu_start(start, STOP, count=256 if literal else (100000 if kind == 46 else 4096))
            assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == STOP
            if kind == 46:
                q, r = division(x, y, op != 0)
                expected = q.to_bytes(16, "little") + r.to_bytes(16, "little")
                assert cpu.mem_read(DATA, 32) == expected, (arch, op, x, y, q, r)
                result = division(q, r, False)[0] & ((1 << 64) - 1) if op == 2 else q >> 64
                assert cpu.reg_read(out) == result, (arch, op, x, y, result)
                runs += 1
                continue
            if kind == 43 and op in (32, 33):
                sign = (1 << 127) if op == 33 else 0
                exact = ((x ^ sign) - sign) * ((y ^ sign) - sign)
                overflow = not (-sign <= exact <= mask - sign)
                assert cpu.reg_read(out) == overflow, (arch, op, x, y, overflow)
                assert cpu.mem_read(DATA, 32) == (exact & mask).to_bytes(16, "little") + right
                runs += 1
                continue
            if kind >= 43:
                if kind == 47:
                    y &= (1 << 64) - 1
                value = x + 7 * y if kind == 44 else wide_result(op, x, field if kind == 45 else y)
                writes = op < 6 or 16 <= op < 29 or op in (30, 31)
                stored = (value & mask) if writes else x
                result = stored >> 64 if writes else int(value)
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
