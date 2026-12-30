"""Inspect Darwin object records and execute a freestanding linked C entry."""
from pathlib import Path
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as arm
from unicorn import x86_const as x86


ARCH = sys.argv[3]
assert ARCH in ("arm64", "x86_64")
ARM = ARCH == "arm64"


def commands(data, kind):
    magic, cpu, subtype, filetype, count, size = struct.unpack_from("<6I", data)
    assert (magic, filetype) == (0xFEEDFACF, kind)
    expected = (0x100000C, 0) if ARM else (0x1000007, 3)
    assert (cpu, subtype & 0x00FFFFFF) == expected
    pos = 32
    for _ in range(count):
        tag, length = struct.unpack_from("<II", data, pos)
        assert length >= 8 and length % 8 == 0
        yield tag, pos
        pos += length
    assert pos == 32 + size


def inspect(data):
    cmds = dict(commands(data, 1))
    assert struct.unpack_from("<II", data, cmds[0x32] + 8) == (1, 0xB0000)
    section = cmds[0x19] + 72
    assert data[section:section + 7] == b"__text\0"
    assert data[section + 16:section + 23] == b"__TEXT\0"
    size, text, align, reloc, count = struct.unpack_from("<Q4I", data, section + 40)
    assert align == 4 and text % 16 == 0 and count == 3
    sym, n, strings, length = struct.unpack_from("<4I", data, cmds[2] + 8)
    assert n == 3 and strings + length == len(data)
    assert struct.unpack_from("<6I", data, cmds[11] + 8) == (0, 0, 0, 2, 2, 1)
    symbols = []
    for i in range(n):
        index, flags, address = struct.unpack_from("<IIQ", data, sym + 16 * i)
        name = data[strings + index:].split(b"\0", 1)[0]
        assert flags == (0x10F if i < 2 else 1)
        assert address % 16 == 0 and address < size
        symbols.append((name, address))
    assert [name for name, _ in symbols] == [b"_combine", b"_add_words", b"_adjust"]
    if ARM:
        # Non-leaf combine must save the link and establish a frame chain.
        assert struct.unpack_from("<2I", data, text) == (0xA9BF7BFD, 0x910003FD)
        # The leaf add_words starts at a separate symbol and needs no record.
        assert struct.unpack_from("<I", data, text + symbols[1][1])[0] != 0xA9BF7BFD
    previous = symbols[1][1]
    for i, target in enumerate([2, 1, 2]):
        offset, info = struct.unpack_from("<II", data, reloc + 8 * i)
        assert 0 <= offset <= previous - 4 and info == 0x2D000000 | target
        if ARM:
            assert offset % 4 == 0
            assert struct.unpack_from("<I", data, text + offset)[0] == 0x94000000
        else:
            assert data[text + offset - 1:text + offset + 4] == b"\xe8\0\0\0\0"
        previous = offset


def execute(data):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM) if ARM else Uc(UC_ARCH_X86, UC_MODE_64)
    base = entry = None
    for tag, pos in commands(data, 2):
        if tag == 0x19:
            name, addr, length, offset, size = struct.unpack_from("<16s4Q", data, pos + 8)
            if name.rstrip(b"\0") == b"__TEXT":
                cpu.mem_map(addr, (length + 4095) & -4096)
                cpu.mem_write(addr, data[offset:offset + size])
                base = addr - offset
        elif tag == 0x80000028:  # LC_MAIN
            entry, = struct.unpack_from("<Q", data, pos + 8)
    assert base is not None and entry is not None
    top = 0x70000000
    cpu.mem_map(top - 0x4000, 0x5000)
    rand = random.Random(42)
    mask = (1 << 64) - 1
    cases = [(0, 0), (mask, 1), (1, mask), (1 << 63, 42)]
    cases += [(rand.getrandbits(64), rand.getrandbits(64)) for _ in range(128)]
    if ARM:
        sp, pc, first, second, result = (arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC,
            arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1, arm.UC_ARM64_REG_X0)
    else:
        sp, pc, first, second, result = (x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP,
            x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RAX)
    for a, b in cases:
        if ARM:
            cpu.reg_write(sp, top)
            cpu.reg_write(arm.UC_ARM64_REG_LR, top)
            cpu.reg_write(arm.UC_ARM64_REG_X18, 0x13579BDF)
            cpu.reg_write(arm.UC_ARM64_REG_X29, 0x12345670)
        else:
            cpu.mem_write(top - 8, struct.pack("<Q", top))
            cpu.reg_write(sp, top - 8)
        cpu.reg_write(first, a)
        cpu.reg_write(second, b)
        cpu.emu_start(base + entry, top, count=4096)
        assert cpu.reg_read(pc) == top
        assert cpu.reg_read(sp) == top
        if ARM:
            assert cpu.reg_read(arm.UC_ARM64_REG_X18) == 0x13579BDF
            assert cpu.reg_read(arm.UC_ARM64_REG_X29) == 0x12345670
        expected = (3 * (3 * a + (b ^ 13) + b) + (a ^ 13)) ^ (b + 1)
        assert cpu.reg_read(result) == expected & mask, (a, b, cpu.reg_read(result))
    print(f"{ARCH} Mach-O linked C calls passed for {len(cases)} inputs")


inspect(Path(sys.argv[1]).read_bytes())
execute(Path(sys.argv[2]).read_bytes())
