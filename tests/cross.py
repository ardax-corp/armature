"""Execute the same ELF function for all supported architectures, independent of host."""
from pathlib import Path
from enum import Enum
import subprocess
import re
import random
import struct
import sys

from unicorn import riscv_const as rv, UC_ARCH_RISCV, UC_MODE_RISCV64
from unicorn import UcError, UC_ERR_INSN_INVALID, UC_ERR_EXCEPTION, Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_MODE_ARM, UC_MODE_64, UC_HOOK_MEM_WRITE
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP
from unicorn.x86_const import UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, UC_X86_REG_RSP, UC_X86_REG_RIP

from unicorn.arm64_const import UC_ARM64_REG_X2, UC_ARM64_REG_X3, UC_ARM64_REG_X4, UC_ARM64_REG_X5, UC_ARM64_REG_X6, UC_ARM64_REG_X7
from unicorn.x86_const import UC_X86_REG_RDX, UC_X86_REG_RCX, UC_X86_REG_R8, UC_X86_REG_R9

BASE = 0x10000
STOP = BASE + 4096
MASK = (1 << 64) - 1


def reference(a, b):
    mask = a | (-17 & (0xffffffff ^ b))
    return (((a + b * (0x123456789abcdef0 - mask)) * a) ^ b) & MASK


def flow(a, b):
    sign = 1 << 63
    if a == b:
        x = 7
    elif (a ^ sign) < (b ^ sign):
        x = 3 + (a < b)
    else:
        x = a - b
    x = (2 * x) & MASK
    while x & 15:
        x = (2 * x) & MASK
    return x


def mix(a, b, x, y, z, k):
    mask = 0xffffffff
    low = ((a + b) ** 2 & MASK) < a
    product = (x - y) * z & mask
    sign = (product ^ (1 << 31)) < ((k & mask) ^ (1 << 31))
    return ((product - 19) ^ (low - sign)) & mask


def swaps(a, b):
    original = a
    for _ in range(a & 7):
        a, b = b, a
    return (a - b + original) & MASK


def reduction(a, b):
    return (a * b - sum(a + i for i in range(1, 37))) & MASK


def wide(*args):
    words, n = args[:-1], args[-1]
    result = 0
    for value in words[n:] + words[:n]:
        result = (result * 31 + value) & MASK
    return result


def spill_loop(a, b):
    for left in range(b & 3, -1, -1):
        original = a ^ (20 + left)
        a = (original + 210 + 20 * left) & MASK
    return a ^ original


def split_words(a, b):
    x = a if a < 1 << 63 else a - (1 << 64)
    y = b if b < 1 << 63 else b - (1 << 64)
    quotient = abs(x) // 3
    remainder = abs(y) % 5
    return ((-quotient if x < 0 else quotient) ^ (-remainder if y < 0 else remainder)) & MASK


def unpack(a, b):
    signed = b if b < 1 << 63 else b - (1 << 64)
    return ((a << 13) ^ (signed >> 7)) & MASK


class Trap(Enum):
    OVERFLOW = 1
    ZERO = 2
    COUNT = 4


def signed(x):
    return x if x < 1 << 63 else x - (1 << 64)


def checked(value):
    return value & MASK if -(1 << 63) <= value < 1 << 63 else Trap.OVERFLOW


def choose(a, b):
    x, y = signed(a), signed(b)
    if x >= y:
        return checked(x - y)
    if isinstance(checked(x * 2), Trap):
        return Trap.OVERFLOW
    return checked(x * 2 + y)


def series(a, b):
    x = signed(a)
    for i in range(signed(b)):
        if isinstance(checked(x * 3), Trap):
            return Trap.OVERFLOW
        x = x * 3 + i
        if isinstance(checked(x), Trap):
            return Trap.OVERFLOW
    return x & MASK


def divide(a, b):
    x, y = signed(a), signed(b)
    if not y:
        return Trap.ZERO
    q = abs(x) // abs(y)
    return checked(-q if (x < 0) != (y < 0) else q)


def modulo(a, b):
    x, y = signed(a), signed(b)
    if not y:
        return Trap.ZERO
    r = abs(x) % abs(y)
    return (-r if x < 0 else r) & MASK


def left_shift(a, b):
    return (a << b) & MASK if b < 64 else Trap.COUNT


def right_shift(a, b):
    return (signed(a) >> b) & MASK if b < 64 else Trap.COUNT


def negate(a, b):
    return checked(-signed(a))


def product(a, b):
    return checked(signed(a) * signed(b))


def add(a, b):
    return checked(signed(a) + signed(b))


def difference(a, b):
    return checked(signed(a) - signed(b))


def coil_boundaries():
    # Compare the same boundary cases used by all three emulated targets
    # with a separately compiled Coil executable, including panic messages.
    messages = {Trap.OVERFLOW: "integer overflow", Trap.ZERO: "division by zero",
                Trap.COUNT: "shift count out of range"}
    low, high = -(1 << 63), (1 << 63) - 1
    shifts = [(-3, y) for y in (-1, 0, 63, 64)]
    divisions = [(low, -1), (-1, 0), (low, 1)]
    for fn, pairs in [(left_shift, shifts), (right_shift, shifts), (divide, divisions),
                      (modulo, divisions), (product, [(low, -1), (-1, low), (low, 0)]),
                      (add, [(high, 1), (low, -1)]), (difference, [(low, 1), (high, -1)]),
                      (negate, [(low, 0), (high, 0)]), (series, [(low, 0), (low, 1)])]:
        name = "sum" if fn is add else fn.__name__
        for x, y in pairs:
            expected = fn(x & MASK, y & MASK)
            run = subprocess.run([Path(sys.argv[1]) / "coil-reference", name, str(x), str(y)],
                                 capture_output=True, text=True, timeout=10)
            if isinstance(expected, Trap):
                assert run.returncode and messages[expected] in run.stderr, (name, x, y, run)
            else:
                assert not run.returncode and int(run.stdout) == signed(expected), (name, x, y, run)
    print("Coil boundary values and panic reasons passed")


CHECKED = (left_shift, right_shift, negate, product, divide, modulo, add, difference)


def memory(words, index):
    old = words[index]
    words[index] = (old + words[0]) & MASK
    words[1] = old ^ words[0]
    words[2] = (words[2] & 0xffffffff00000000) | ((words[index] & 0xffffffff) ^ 0xa5a5a5a5)
    return words[1]


def narrow(word, value):
    acc = word
    raw = word.to_bytes(8, "little")
    for size in (1, 2):
        for signed in (True, False):
            field = int.from_bytes(raw[:size], "little", signed=signed)
            acc = (acc * 31 + (field & 0xffffffff)) & MASK
            acc = (acc * 31 + field) & MASK
    signed = int.from_bytes(value.to_bytes(8, "little")[:4], "little", signed=True)
    updated = (word & ~65535) | (value & 255) | ((acc & 255) << 8)
    return ((updated ^ signed) + acc) & MASK, updated


def check(arch, machine, cpu, arg0, arg1, result, suffix, oracle):
    obj = (Path(sys.argv[1]) / (arch + suffix + ".o")).read_bytes()
    assert obj[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<HH", obj, 16) == (1, machine)
    table, = struct.unpack_from("<Q", obj, 40)
    offset, size = struct.unpack_from("<QQ", obj, table + 64 + 24)
    assert 0 < size < 4096
    cpu.mem_map(BASE, 12288)
    sp = UC_ARM64_REG_SP if arch == "aarch64" else UC_X86_REG_RSP
    if arch == "riscv64":
        sp = rv.UC_RISCV_REG_SP
        assert struct.unpack_from("<I", obj, 48)[0] == 4
    top = STOP + 4096
    entry = top - 8 if arch == "x86_64" else top
    writes = []
    data_base = top + 256
    stores = []

    def check_stack(uc, access, addr, size, value, data):
        if oracle in (memory, narrow) and data_base <= addr and addr + size <= data_base + 32:
            stores.append((addr - data_base, size))
            return
        current = uc.reg_read(sp)
        # Unicorn reports PUSH before decrementing the stack pointer.
        if arch == "x86_64" and addr == current - 8 and size == 8:
            assert 0x50 <= uc.mem_read(uc.reg_read(UC_X86_REG_RIP), 1)[0] <= 0x57
            assert STOP <= addr < entry
            writes.append(addr)
            return
        assert current <= addr and addr + size <= entry, (arch, suffix, addr)
        assert (entry - current) % 16 == 0
        writes.append(addr)

    cpu.hook_add(UC_HOOK_MEM_WRITE, check_stack)
    cpu.mem_write(BASE, obj[offset:offset + size])
    rng = random.Random(42)
    edges = [0, 1, (1 << 63) - 1, 1 << 63, MASK]
    if oracle in CHECKED:
        mir = (Path(sys.argv[1]) / (suffix[1:] + ".mir")).read_text()
        site = int(re.search(r"v(\d+) = i(?:add|sub|mul|div|rem|shl|shr|neg) ", mir)[1])
        edges += [2, MASK - 1, MASK - 2, 63, 64, 65, 1 << 32, (1 << 32) - 1]
    if oracle is narrow:
        edges += [127, 128, 255, 32767, 32768, 65535, (1 << 31) - 1, 1 << 31]
    cases = [(a, b) for a in edges for b in edges]
    cases.extend((rng.getrandbits(64), rng.getrandbits(64)) for _ in range(512))
    for case, (a, b) in enumerate(cases):
        if oracle is series:
            b = ((b % 31) - 5) & MASK
        extra = []
        if oracle in (mix, wide):
            regs = ([UC_ARM64_REG_X2, UC_ARM64_REG_X3, UC_ARM64_REG_X4, UC_ARM64_REG_X5]
                    if arch == "aarch64" else
                    [UC_X86_REG_RDX, UC_X86_REG_RCX, UC_X86_REG_R8, UC_X86_REG_R9])
            # Deliberately leave nonzero upper bits on narrow ABI inputs.
            extra = [rng.getrandbits(64) for _ in regs]
            if arch == "riscv64":
                regs = [rv.UC_RISCV_REG_A0 + i for i in range(2, 6)]
                if oracle is mix:
                    extra = [((v & 0x7fffffff) - (v & 0x80000000)) & MASK for v in extra]
            if oracle is wide:
                if arch == "riscv64":
                    regs.extend([rv.UC_RISCV_REG_A6, rv.UC_RISCV_REG_A7])
                if arch == "aarch64":
                    regs.extend([UC_ARM64_REG_X6, UC_ARM64_REG_X7])
                extra = [rng.getrandbits(64) for _ in range(17)] + [case % 5]
                cpu.mem_write(top, b"".join(struct.pack("<Q", x) for x in extra[len(regs):]))
            for reg, value in zip(regs, extra):
                cpu.reg_write(reg, value)
        if oracle is narrow:
            stores.clear()
            expected, updated = narrow(a, b)
            cpu.mem_write(data_base, struct.pack("<Q", a))
            a = data_base
        elif oracle is memory:
            stores.clear()
            words = [a, b, MASK ^ a, MASK ^ b]
            index = case % 4
            cpu.mem_write(data_base, struct.pack("<4Q", *words))
            expected = memory(words, index)
            a, b = data_base + 8 * index, data_base
        else:
            expected = oracle(a, b, *extra)
        cpu.reg_write(arg0, a)
        cpu.reg_write(arg1, b)
        writes.clear()
        cpu.reg_write(sp, entry)
        if arch == "riscv64":
            cpu.reg_write(rv.UC_RISCV_REG_RA, STOP)
        elif arch == "aarch64":
            cpu.reg_write(UC_ARM64_REG_LR, STOP)
        else:
            cpu.mem_write(entry, struct.pack("<Q", STOP))
        try:
            cpu.emu_start(BASE, STOP, count=4096)
        except UcError as error:
            if not isinstance(expected, Trap):
                raise AssertionError((arch, suffix, a, b)) from error
            assert error.errno in (UC_ERR_INSN_INVALID, UC_ERR_EXCEPTION)
            assert cpu.reg_read(arg0) == expected.value, (arch, suffix, a, b)
            assert cpu.reg_read(sp) == entry
            if oracle in CHECKED:
                assert cpu.reg_read(arg1) == site, (arch, suffix, "wrong MIR value ID")
            continue
        assert not isinstance(expected, Trap), (arch, suffix, a, b, "missed trap")
        pc = UC_ARM64_REG_PC if arch == "aarch64" else UC_X86_REG_RIP
        if arch == "riscv64":
            pc = rv.UC_RISCV_REG_PC
            if oracle is mix:
                assert cpu.reg_read(result) == ((expected ^ 0x80000000) - 0x80000000) & MASK
        assert cpu.reg_read(pc) == STOP, (arch, suffix, "failed to return")
        assert cpu.reg_read(sp) == top, (arch, suffix, "stack not restored")
        if arch != "x86_64" or oracle not in (series, choose, product, divide, modulo, left_shift, right_shift):
            assert bool(writes) == (oracle in (reduction, spill_loop, wide)), (arch, suffix)
        mask = 0xffffffff if oracle is mix else MASK
        assert cpu.reg_read(result) & mask == expected, (arch, suffix, a, b)
        if oracle is narrow:
            assert cpu.mem_read(data_base, 8) == struct.pack("<Q", updated)
            assert stores == [(0, 2), (1, 1)], (arch, stores)
        if oracle is memory:
            assert cpu.mem_read(data_base, 32) == struct.pack("<4Q", *words)
            assert stores == [(index * 8, 8), (8, 8), (16, 4)], (arch, stores)
    print(arch + suffix, len(cases), "cross executions passed")


coil_boundaries()
for suffix, oracle in [
    ("", reference), ("-flow", flow), ("-typed", mix), ("-blocks", swaps),
    ("-memory", memory), ("-narrow", narrow),
    ("-reduction", reduction), ("-loop", spill_loop), ("-wide", wide),
    ("-negate", negate), ("-right_shift", right_shift),
    ("-divide", divide), ("-modulo", modulo), ("-left_shift", left_shift),
    ("-product", product), ("-sum", add), ("-difference", difference),
    ("-choose", choose), ("-series", series), ("-unpack", unpack), ("-split_words", split_words),
]:
    check("x86_64", 62, Uc(UC_ARCH_X86, UC_MODE_64),
          UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, suffix, oracle)
    check("aarch64", 183, Uc(UC_ARCH_ARM64, UC_MODE_ARM),
          UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X0, suffix, oracle)

    if oracle in CHECKED or oracle in (mix, swaps, memory, narrow, reduction, spill_loop, wide,
                                       choose, series, unpack, split_words):
        check("riscv64", 243, Uc(UC_ARCH_RISCV, UC_MODE_RISCV64),
              rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_A0, suffix, oracle)
