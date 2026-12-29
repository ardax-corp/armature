"""Call a test double that clobbers every volatile integer register."""
from pathlib import Path
import random
import struct
import sys

import unicorn as u
from unicorn import riscv_const as rv, arm64_const as arm, x86_const as x86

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
        preserved = [getattr(x86, "UC_X86_REG_" + r)
                     for r in ("RBX", "RBP", "R12", "R13", "R14", "R15")]
        result = x86.UC_X86_REG_RAX
        volatile = args + [result, x86.UC_X86_REG_R10, x86.UC_X86_REG_R11]
        sp, pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
        ret, pushed = b"\xc3", 8
    elif arch == "riscv64":
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        args = [rv.UC_RISCV_REG_A0 + i for i in range(8)]
        volatile = args + [getattr(rv, f"UC_RISCV_REG_T{i}") for i in range(7)]
        preserved = [getattr(rv, f"UC_RISCV_REG_S{i}") for i in range(12)]
        result = args[0]
        sp, pc = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
        ret, pushed = struct.pack("<I", 0x8067), 0
    else:
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        volatile = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(18)]
        args = volatile[:8]
        preserved = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(19, 30)]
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
        # Check after clobbering volatile registers, without looking at the
        # outgoing arguments, the caller's inputs or the return address.
        begin = stack + (10 - len(args)) * 8
        end = TOP - pushed
        raw = uc.mem_read(begin, end - begin)
        visible = {word for word, in struct.iter_unpack("<Q", raw)}
        kept = {uc.reg_read(reg) for reg in preserved}
        visible.update(kept)
        if len(calls) <= 2:
            # These four words cross both calls. No per-call stack saves
            # should be necessary even for the callback pointer passed on the stack.
            assert {a, b, total, CALLBACK} <= kept, (arch, len(calls), kept)
        required = [{a, b, total, CALLBACK}, {a, b, total, CALLBACK},
                    {value, *words}][len(calls) - 1]
        assert required <= visible, (arch, len(calls), required - visible)
        uc.reg_write(result, combine(values))

    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=CALLBACK, end=CALLBACK)
    rng = random.Random(42)
    for _ in range(512):
        a, b = rng.getrandbits(64), rng.getrandbits(64)
        total = (a + b) & MASK
        words = [total ^ i for i in range(1, 19)]
        first = [b, a, total, b, a, b, a, b, total, a]
        second = [a, b, total, a, b, a, b, a, total, b]
        value = combine(second) ^ total
        third = [value, a, b, total, 18, 2, a, b, 18, value]
        calls.clear()
        # A previous invocation must not accidentally supply a missing word.
        cpu.mem_write(TOP - 4096, bytes(4096))
        for reg in preserved:
            cpu.reg_write(reg, 0x12340000 + reg)
        inputs = [0, a, b, 3, 4, 5, 6, 7, CALLBACK]
        stack = b"".join(struct.pack("<Q", v) for v in inputs[len(args):])
        cpu.mem_write(TOP, stack)
        for reg, arg in zip(args, inputs):
            cpu.reg_write(reg, arg)
        cpu.reg_write(sp, TOP - pushed)
        if pushed:
            cpu.mem_write(TOP - pushed, struct.pack("<Q", STOP))
        else:
            cpu.reg_write(rv.UC_RISCV_REG_RA if arch == "riscv64" else arm.UC_ARM64_REG_LR, STOP)
        cpu.emu_start(BASE, STOP, count=2048)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert cpu.mem_read(TOP, len(stack)) == stack
        assert all(cpu.reg_read(reg) == 0x12340000 + reg for reg in preserved)
        assert calls == [first, second, third], (arch, calls)
        assert cpu.reg_read(result) == (combine(third) + value + 171 + sum(words)) & MASK
    print(arch, "512 callback executions passed")


check("x86_64")
check("aarch64")
check("riscv64")


def stress_rv64():
    # I32 values passed through registers and stack must be sign-extended.
    code = (Path(sys.argv[1]) / "rv64-stress.bin").read_bytes()
    cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
    entry, callback_pc, stop, top = 0x10000, 0x20000, 0x21000, 0x30000
    cpu.mem_map(entry, top - entry)
    cpu.mem_write(entry, code)
    cpu.mem_write(callback_pc, struct.pack("<I", 0x8067))
    args = [rv.UC_RISCV_REG_A0 + i for i in range(8)]
    temps = [getattr(rv, f"UC_RISCV_REG_T{i}") for i in range(7)]
    calls = []

    def extend(x):
        return ((x & 0x7fffffff) - (x & 0x80000000)) & MASK

    def callback(uc, address, length, data):
        sp = uc.reg_read(rv.UC_RISCV_REG_SP)
        assert sp % 16 == 0 and 4000 <= top - sp < 8192
        words = [uc.reg_read(reg) for reg in args]
        words.extend(struct.unpack("<QQ", uc.mem_read(sp, 16)))
        assert words == [extend(x - i) for i in range(504, 514)]
        calls.append(x)
        for reg in args + temps:
            uc.reg_write(reg, 0xdeadbeefdeadbeef)
        uc.reg_write(args[0], extend(0x80001000))

    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=callback_pc, end=callback_pc)
    for x in (0, 509, 0x80000000, 0x7fffffff, 0xffffffff):
        cpu.reg_write(args[0], callback_pc)
        cpu.reg_write(args[1], extend(x))
        cpu.reg_write(rv.UC_RISCV_REG_RA, stop)
        cpu.reg_write(rv.UC_RISCV_REG_SP, top)
        cpu.emu_start(entry, stop, count=20000)
        assert cpu.reg_read(rv.UC_RISCV_REG_PC) == stop
        assert cpu.reg_read(rv.UC_RISCV_REG_SP) == top
        assert cpu.reg_read(args[0]) == extend(0x80001000 + 514 * x - sum(range(514)))
    assert len(calls) == 5
    print("riscv64 large frames and signed I32 calls passed")


stress_rv64()
