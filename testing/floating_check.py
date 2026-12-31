"""Compare complete scalar functions against seeded IEEE bit patterns."""
from itertools import product
import math
import operator
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

BASE, STACK, STOP = 0x10000, 0x20000, 0x21000
FORMATS = {32: "<f", 64: "<d"}


def bits(value, width):
    try:
        return int.from_bytes(struct.pack(FORMATS[width], value), "little")
    except OverflowError:
        return bits(math.copysign(math.inf, value), width)


def number(value, width):
    return struct.unpack(FORMATS[width], value.to_bytes(width // 8, "little"))[0]


def divide(a, b):
    if b:
        return a / b
    if not a or math.isnan(a):
        return math.nan
    return math.copysign(math.inf, a * math.copysign(1, b))


def unordered(a, b):
    return math.isnan(a) or math.isnan(b)


OPS = (operator.add, operator.sub, operator.mul, divide, lambda a, b: a,
       operator.eq, operator.ne, operator.lt, operator.le, operator.gt, operator.ge,
       lambda a, b: not unordered(a, b), unordered)


def integer_bits(value, width, out, signed):
    if signed and value >> (width - 1):
        value -= 1 << width
    # Round in integers before packing to avoid I64 -> F64 -> F32 double rounding.
    precision = 24 if out == 32 else 53
    step = 1 << max(0, abs(value).bit_length() - precision)
    q, remainder = divmod(value, step)
    if 2 * remainder > step or (2 * remainder == step and q & 1):
        q += 1
    return bits(float(q * step), out)


def saturated(value, width, signed):
    if math.isnan(value):
        return 0
    limit = 1 << (width - signed)
    low = -limit if signed else 0
    return int(max(low, min(limit - 1, value))) & ((1 << width) - 1)


def inputs(width, integer=False, saturate=False, unary=False):
    rng = random.Random(347)
    special = [bits(x, width) for x in (0., -0., 1., -1., math.inf, -math.inf, math.nan)]
    special += [1, (1 << (width - 1)) + 1, bits(math.inf, width) - 1]
    if unary:
        signaling = bits(math.inf, width) | 0x1234
        negative = signaling | (1 << (width - 1))
        yield signaling, negative
        yield negative, signaling
    if saturate:
        # Adjacent representable values on either side of every boundary.
        for power in (31, 32, 63, 64):
            for delta in (-1, 0, 1):
                raw = bits(1 << power, width) + delta
                negative = raw | (1 << (width - 1))
                yield raw, negative
                yield negative, raw
        for frac in (0.25, 0.75, 1.5, 2.75, 2147483647.75):
            yield bits(frac, width), bits(-frac, width)
            yield bits(-frac, width), bits(frac, width)
    if integer:
        high = 1 << (width - 1)
        special = [0, 1, high - 1, high, 2 * high - 1]
        for precision in (24, 53):
            if width > precision:
                half = high >> precision
                for delta in (half - 1, half, half + 1, 3 * half, 3 * half + 1):
                    yield high + delta, high + delta
        special += [2, high + 1, 2 * high - 2, high // 2, high // 2 + 1]
    yield from product(special, repeat=2)
    for _ in range(500):
        yield rng.getrandbits(width), rng.getrandbits(width)


def check_rv_precision(code, w, op):
    # Unicorn 2.1.4 clears bits 63:32 after FADD.S even with D enabled.
    # Check the instruction format independently and compare only the
    # low word for single-precision results on this emulator.
    decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
    ops = [i.mnemonic for i in decoder.disasm(code, 0)]
    if op == 4:
        name = "fcvt.d.s" if w == 32 else "fcvt.s.d"
    else:
        name = ("fadd", "fsub", "fmul", "fdiv")[op] + (".s" if w == 32 else ".d")
    move = "fmv.s" if w == 32 else "fmv.d"
    assert ops == [name, "ret"] or (op != 4 and ops == [name, move, "ret"]), (w, op, ops, code.hex())


def wide_values(width):
    mask = (1 << 128) - 1
    precision = 24 if width == 32 else 53
    # Cover every normalization distance and both tie parities. The
    # last midpoint at F32 is the threshold for positive infinity.
    for exponent in range(128):
        base = 1 << exponent
        offsets = [0]
        if exponent >= precision:
            half = 1 << (exponent - precision)
            offsets += [half, 3 * half, base - half]
        for offset in offsets:
            for delta in (-1, 0, 1):
                value = base + offset + delta
                yield value & mask
                yield -value & mask
    rng = random.Random(128 + width)
    for _ in range(512):
        yield rng.getrandbits(128)


def saturation_values(width):
    # Every exponent, including all-ones, with zero and maximal fraction.
    fraction = 23 if width == 32 else 52
    inf = bits(math.inf, width)
    for sign in (0, 1 << (width - 1)):
        for exponent in range((inf >> fraction) + 1):
            base = sign | (exponent << fraction)
            yield base
            yield base | ((1 << fraction) - 1)
        for power in (0, 31, 32, 63, 64, 126, 127, 128):
            raw = bits(float(1 << power), width)
            for delta in (-1, 0, 1):
                yield sign | (raw + delta)
    rng = random.Random(901)
    for _ in range(1024):
        yield rng.getrandbits(width)


def check_wide(arch, cpu, args, result, link, pc, sp):
    cpu.mem_map(BASE + 0x8000, 4096)
    cases = list(product((49, 50), (32, 64), (0, 1)))
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "wide-float"
        path.write_bytes(b"".join(struct.pack("<5Bq", op, width, signed, 0, 0, 0)
                                  for op, width, signed in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])
    pos = 0
    runs = {49: 0, 50: 0}
    dest = STACK + 16
    for i, (op, width, signed) in enumerate(cases):
        length = int.from_bytes(data[pos:pos + 2], "little")
        assert 0 < length <= 512, (arch, width, signed, length)
        start = BASE + 0x8000 + 512 * i
        cpu.mem_write(start, data[pos + 2:pos + 2 + length])
        pos += 2 + length
        values = wide_values if op == 49 else saturation_values
        for value in values(width):
            if op == 49:
                cpu.reg_write(args[0], value & ((1 << 64) - 1))
                cpu.reg_write(args[1], value >> 64)
                expected = integer_bits(value, 128, width, signed)
            else:
                cpu.reg_write(args[0], dest)
                cpu.reg_write(args[1], value)
                expected = saturated(number(value, width), 128, signed)
                cpu.mem_write(dest, ((1 << 128) - 1 - expected).to_bytes(16, "little"))
            if link is None:
                cpu.reg_write(sp, STACK - 8)
                cpu.mem_write(STACK - 8, struct.pack("<Q", STOP))
            else:
                cpu.reg_write(sp, STACK)
                cpu.reg_write(link, STOP)
            cpu.emu_start(start, STOP, count=1024)
            assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == STACK
            if op == 49:
                actual = cpu.reg_read(result) & ((1 << width) - 1)
            else:
                actual = int.from_bytes(cpu.mem_read(dest, 16), "little")
            assert actual == expected, (arch, op, width, signed, hex(value), hex(actual), hex(expected))
            runs[op] += 1
    assert pos == len(data)
    print(arch, runs[49], "I128 to float conversions passed")
    print(arch, runs[50], "float to I128 conversions passed")


def check(arch):
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        reg, pc, sp = x86.UC_X86_REG_XMM0, x86.UC_X86_REG_RIP, x86.UC_X86_REG_RSP
        link = None
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        reg, pc, sp = arm.UC_ARM64_REG_Q0, arm.UC_ARM64_REG_PC, arm.UC_ARM64_REG_SP
        link = arm.UC_ARM64_REG_LR
    else:
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
        reg, pc, sp = rv.UC_RISCV_REG_F10, rv.UC_RISCV_REG_PC, rv.UC_RISCV_REG_SP
        link = rv.UC_RISCV_REG_RA
    gp_result = {"x86_64": x86.UC_X86_REG_RAX, "aarch64": arm.UC_ARM64_REG_X0,
               "riscv64": rv.UC_RISCV_REG_A0}[arch]
    gp_args = {"x86_64": (x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI),
               "aarch64": (arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1),
               "riscv64": (rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1)}[arch]
    cases = list(product((32, 64), range(26), (0, 1)))
    cpu.mem_map(BASE, (128 * len(cases) + 4095) & ~4095)
    cpu.mem_map(STACK - 4096, 12288)
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "floating"
        path.write_bytes(b"".join(struct.pack("<5Bq", 39, w, op, swap, 0, 0)
                                  for w, op, swap in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])
    pos = runs = 0
    for i, (w, op, swap) in enumerate(cases):
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += length + 1
        assert 0 < length < 128, (arch, cases[i], length)
        start = BASE + 128 * i
        cpu.mem_write(start, code)
        if arch == "riscv64" and op < 5:
            check_rv_precision(code, w, op)
        out = 96 - w if op == 4 else w
        if 15 <= op < 23:
            out = 32 if op in (15, 17, 19, 21) else 64
        upper = 0xffffffff00000000 if w == 32 else 0
        for a, b in inputs(w, integer=15 <= op < 19, saturate=19 <= op < 23, unary=op >= 23):
            cpu.reg_write(reg, a | upper)
            cpu.reg_write(reg + 1, b | upper)
            if link is None:
                cpu.reg_write(sp, STACK - 8)
                cpu.mem_write(STACK - 8, struct.pack("<Q", STOP))
            else:
                cpu.reg_write(sp, STACK)
                cpu.reg_write(link, STOP)
            if op >= 23:
                raw = b if swap else a
                sign = 1 << (w - 1)
                if op == 23:
                    expected = raw ^ sign
                elif op == 24:
                    expected = raw & ~sign
                else:
                    value = number(raw, w)
                    expected = math.sqrt(value) if value >= 0 else math.nan
            elif op < len(OPS):
                x, y = number(a, w), number(b, w)
                expected = OPS[op](y, x) if swap else OPS[op](x, y)
            else:
                expected = b if swap else a
                if op >= 19:
                    expected = saturated(number(expected, w), out, op < 21)
                elif op >= 15:
                    expected = integer_bits(expected, w, out, op < 17)
                if op == 13 or op >= 19:
                    cpu.reg_write(gp_result, 0xdeadbeef)
                else:
                    cpu.reg_write(reg, 0xdeadbeef)
                    for arg, raw in zip(gp_args, (a, b)):
                        high = upper if arch != "riscv64" or raw >> 31 else 0
                        cpu.reg_write(arg, raw | high)
            cpu.emu_start(start, STOP, count=32)
            assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == STACK
            if op >= 23:
                actual = cpu.reg_read(reg) & ((1 << w) - 1)
                if op == 25:
                    assert (math.isnan(number(actual, w)) if math.isnan(expected)
                            else actual == bits(expected, w)), (arch, cases[i], hex(raw), code.hex())
                else:
                    assert actual == expected, (arch, cases[i], hex(raw), hex(actual), code.hex())
                runs += 1
                continue
            if op >= len(OPS):
                actual = cpu.reg_read(gp_result if op == 13 or op >= 19 else reg)
                if arch == "riscv64" and (op == 13 or op >= 19) and out == 32:
                    expected |= 0xffffffff00000000 if expected >> 31 else 0
                else:
                    actual &= (1 << out) - 1
                assert actual == expected, (arch, cases[i], hex(actual), hex(expected), code.hex())
                runs += 1
                continue
            if op >= 5:
                actual = cpu.reg_read(gp_result)
                assert actual == expected, (arch, cases[i], hex(a), hex(b), actual, expected, code.hex())
                runs += 1
                continue
            result = cpu.reg_read(reg)
            actual = result & ((1 << out) - 1)
            assert (actual == bits(expected, out) or
                    math.isnan(expected) and math.isnan(number(actual, out))), (
                        arch, cases[i], hex(a), hex(b), hex(actual), expected, code.hex())
            runs += 1
    assert pos == len(data)
    print(arch, runs, "floating-point executions passed")
    check_wide(arch, cpu, gp_args, reg, link, pc, sp)


if __name__ == "__main__":
    for target in ("x86_64", "aarch64", "riscv64"):
        check(target)
