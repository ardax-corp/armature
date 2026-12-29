"""Execute the same ELF function for all supported architectures, independent of host."""
from pathlib import Path
import random
import struct
import sys

from unicorn import riscv_const as rv, UC_ARCH_RISCV, UC_MODE_RISCV64
from unicorn import Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_MODE_ARM, UC_MODE_64, UC_HOOK_MEM_WRITE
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


def choose(a, b):
    sign = 1 << 63
    return (a * 2 + b if (a ^ sign) < (b ^ sign) else a - b) & MASK


def series(a, b):
    n = b if b < 1 << 63 else b - (1 << 64)
    for i in range(n):
        a = (a * 3 + i) & MASK
    return a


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
        assert current <= addr and addr + size <= entry, (arch, suffix, addr)
        assert (entry - current) % 16 == 0
        writes.append(addr)

    cpu.hook_add(UC_HOOK_MEM_WRITE, check_stack)
    cpu.mem_write(BASE, obj[offset:offset + size])
    rng = random.Random(42)
    edges = [0, 1, (1 << 63) - 1, 1 << 63, MASK]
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
        cpu.emu_start(BASE, STOP, count=2048)
        pc = UC_ARM64_REG_PC if arch == "aarch64" else UC_X86_REG_RIP
        if arch == "riscv64":
            pc = rv.UC_RISCV_REG_PC
            if oracle is mix:
                assert cpu.reg_read(result) == ((expected ^ 0x80000000) - 0x80000000) & MASK
        assert cpu.reg_read(pc) == STOP, (arch, suffix, "failed to return")
        assert cpu.reg_read(sp) == top, (arch, suffix, "stack not restored")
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


for suffix, oracle in [
    ("", reference), ("-flow", flow), ("-typed", mix), ("-blocks", swaps),
    ("-memory", memory), ("-narrow", narrow),
    ("-reduction", reduction), ("-loop", spill_loop), ("-wide", wide),
    ("-choose", choose), ("-series", series), ("-unpack", unpack), ("-split_words", split_words),
]:
    check("x86_64", 62, Uc(UC_ARCH_X86, UC_MODE_64),
          UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, suffix, oracle)
    check("aarch64", 183, Uc(UC_ARCH_ARM64, UC_MODE_ARM),
          UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X0, suffix, oracle)

    if oracle in (mix, swaps, memory, narrow, reduction, spill_loop, wide, choose, series, unpack, split_words):
        check("riscv64", 243, Uc(UC_ARCH_RISCV, UC_MODE_RISCV64),
              rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_A0, suffix, oracle)
