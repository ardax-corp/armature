"""Call a test double that clobbers every volatile integer register."""
from pathlib import Path
import random
import struct
import sys

import unicorn as u
from unicorn import arm64_const as arm, x86_const as x86

BASE, CALLBACK, STOP, TOP = 0x10000, 0x11000, 0x12000, 0x15000
MASK = (1 << 64) - 1


def combine(values):
    weights = (1, 2, 3, 5, 7, 11, 13, 17, 19, 23)
    return sum(a * b for a, b in zip(values, weights, strict=True)) & MASK


def check(arch):
    obj = (Path(sys.argv[1]) / (arch + "-callback.o")).read_bytes()
    table, = struct.unpack_from("<Q", obj, 40)
    offset, size = struct.unpack_from("<QQ", obj, table + 64 + 24)
    assert 0 < size < CALLBACK - BASE
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        args = [x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RDX,
                x86.UC_X86_REG_RCX, x86.UC_X86_REG_R8, x86.UC_X86_REG_R9]
        result = x86.UC_X86_REG_RAX
        volatile = args + [result, x86.UC_X86_REG_R10, x86.UC_X86_REG_R11]
        sp, pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
        ret, pushed = b"\xc3", 8
    else:
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        volatile = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(18)]
        args = volatile[:8]
        result = args[0]
        sp, pc = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
        ret, pushed = struct.pack("<I", 0xd65f03c0), 0

    cpu.mem_map(BASE, TOP - BASE + 4096)
    cpu.mem_write(BASE, obj[offset:offset + size])
    cpu.mem_write(CALLBACK, ret)
    calls = []

    def callback(uc, address, length, data):
        stack = uc.reg_read(sp) + pushed
        assert stack % 16 == 0, (arch, "unaligned call")
        values = [uc.reg_read(reg) for reg in args]
        for i in range(10 - len(args)):
            values.append(int.from_bytes(uc.mem_read(stack + i * 8, 8), "little"))
        calls.append(values)
        for reg in volatile:
            uc.reg_write(reg, 0xdeadbeefdeadbeef)
        uc.reg_write(result, combine(values))

    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=CALLBACK, end=CALLBACK)
    rng = random.Random(42)
    for _ in range(512):
        a, b = rng.getrandbits(64), rng.getrandbits(64)
        total = (a + b) & MASK
        first = [b, a, total, b, a, b, a, b, total, a]
        second = [a, b, total, a, b, a, b, a, total, b]
        value = combine(second) ^ total
        third = [value, a, b, total, 18, 2, a, b, 18, value]
        calls.clear()
        inputs = [0, a, b, 3, 4, 5, 6, 7, CALLBACK]
        stack = b"".join(struct.pack("<Q", v) for v in inputs[len(args):])
        cpu.mem_write(TOP, stack)
        for reg, arg in zip(args, inputs):
            cpu.reg_write(reg, arg)
        cpu.reg_write(sp, TOP - pushed)
        if pushed:
            cpu.mem_write(TOP - pushed, struct.pack("<Q", STOP))
        else:
            cpu.reg_write(arm.UC_ARM64_REG_LR, STOP)
        cpu.emu_start(BASE, STOP, count=2048)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert cpu.mem_read(TOP, len(stack)) == stack
        assert calls == [first, second, third], (arch, calls)
        assert cpu.reg_read(result) == (combine(third) + value + 171) & MASK
    print(arch, "512 callback executions passed")


check("x86_64")
check("aarch64")
