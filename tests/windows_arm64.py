"""Run Clang/Armature calls and dispatch the generated ARM64 termination funclets."""
from pathlib import Path
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import (
    UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X18, UC_ARM64_REG_X19,
    UC_ARM64_REG_FP, UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
)

fixture = Path("target/windows-arm64.bin").read_bytes()
length, size, ro, rw, table, entry, machine = struct.unpack_from("<7I", fixture)
obj = fixture[28:28 + length]
image = fixture[28 + length:]
assert machine == 0xaa64 and obj[:2] == b"\x64\xaa"
assert 0 < ro <= table < rw <= size and len(image) <= size
if sys.argv[1] == "extract":
    Path("target/windows-arm64.obj").write_bytes(obj)
    sys.exit(0)


def pe():
    data = Path("target/windows-arm64.exe").read_bytes()
    header, = struct.unpack_from("<I", data, 60)
    arch, count = struct.unpack_from("<HH", data, header + 4)
    assert arch == machine
    opt = header + 24
    start, = struct.unpack_from("<I", data, opt + 16)
    total, = struct.unpack_from("<I", data, opt + 56)
    rows, n = struct.unpack_from("<II", data, opt + 112 + 3 * 8)
    sections = opt + struct.unpack_from("<H", data, header + 20)[0]
    mapped = bytearray(total)
    for i in range(count):
        rva, length, offset = struct.unpack_from("<III", data, sections + i*40 + 12)
        mapped[rva:rva+length] = data[offset:offset+length]
    assert n >= 32 and n % 8 == 0
    return bytes(mapped), start, rows, n // 8


def protected(data, rows, count):
    # Decode the first function's unpacked .xdata and scope table.
    starts = [struct.unpack_from("<I", data, rows + 8*i)[0] for i in range(count)]
    assert starts == sorted(set(starts))
    start, at = struct.unpack_from("<II", data, rows)
    assert at % 4 == 0
    header, scope, ops, handler, n, begin, end, landing, jump = struct.unpack_from("<9I", data, at)
    assert header >> 18 == 0x08500000 >> 18  # X, one epilogue, one code word
    assert start + (header & 0x3ffff)*4 == landing == starts[1]
    assert scope >> 22 == 1 and ops == 0xe3e481e1
    assert struct.unpack_from("<I", data, start + (scope & 0x3ffff)*4)[0] == 0xa8c17bfd
    assert handler and n == 1 and jump == 0 and start < begin < end < landing
    assert struct.unpack_from("<I", data, begin)[0] >> 26 == 0x25  # BL
    assert struct.unpack_from("<II", data, landing) == (0xa9bf7bfd, 0x910003fd)
    return start, begin, landing


def exercise(data, start, rows, count, base, jit):
    guarded, call, cleanup = protected(data, rows, count)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(base, (len(data)+4095) & -4096)
    cpu.mem_write(base, data)
    sp, stop = 0x200000, 0x30000030
    cpu.mem_map(sp-65536, 65536)
    cpu.mem_map(0x30000000, 4096)
    # adjust(a,b) = 3*a+b. The JIT callback enters through its import stub.
    cpu.mem_write(0x30000000, struct.pack("<III", 0x8b000400, 0x8b010000, 0xd65f03c0))
    preserved = {UC_ARM64_REG_X18: 0x1234, UC_ARM64_REG_X19: 0x5678, UC_ARM64_REG_FP: 0x8760}

    def invoke(pc, a, b, until, stack):
        for reg, value in {**preserved, UC_ARM64_REG_X0: a, UC_ARM64_REG_X1: b,
                           UC_ARM64_REG_SP: stack, UC_ARM64_REG_LR: stop}.items():
            cpu.reg_write(reg, value)
        cpu.emu_start(base+pc, until, count=1000)
        assert cpu.reg_read(UC_ARM64_REG_PC) == until

    rng = random.Random(64)
    for _ in range(100):
        a, b = rng.getrandbits(64), rng.getrandbits(64)
        invoke(start, a, b, stop, sp)
        assert cpu.reg_read(UC_ARM64_REG_X0) == (4*a+b) % (1 << 64)
        assert cpu.reg_read(UC_ARM64_REG_SP) == sp
        assert all(cpu.reg_read(k) == v for k, v in preserved.items())

    # Interrupt the protected call. Restore FP/LR using the advertised
    # frame record and pass the interrupted FP to the termination handler.
    cpu.ctl_flush_tb()  # The new stop address lies inside a cached block.
    invoke(guarded, 0x45678, 99, base+call, sp)
    fp = cpu.reg_read(UC_ARM64_REG_FP)
    assert fp == sp-16 and struct.unpack("<QQ", cpu.mem_read(fp, 16)) == (0x8760, stop)
    if jit:
        invoke(cleanup, 1, fp, 0x30000010, sp-4096)
        assert cpu.reg_read(UC_ARM64_REG_X0) == 0x45678
    else:
        invoke(cleanup, 1, fp, stop, sp-4096)
        # The C release callback writes the owner to its volatile global.
        assert struct.pack("<Q", 0x45678) in cpu.mem_read(base, len(data))


count, rva = struct.unpack_from("<II", image, table)
assert count == 2 and rva == table
linked = pe()
for base in (0x140000000, 0x180000000):
    exercise(*linked, base, False)
    exercise(image, entry, table+16, count, base, True)
print("Windows ARM64 COFF, ABI, unwind, cleanup and JIT checks passed")
