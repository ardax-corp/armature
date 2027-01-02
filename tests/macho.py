"""Inspect Darwin object records and execute a freestanding linked C entry."""
from pathlib import Path
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as arm
from unicorn import x86_const as x86

from macho_cleanup import saves


ARCH = sys.argv[3]
PLATFORM = sys.argv[4] if len(sys.argv) > 4 else "macos"
VERSION = {"macos": (1, 0xB0000), "ios": (2, 0xE0000), "ios-simulator": (7, 0xE0000)}[PLATFORM]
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
    assert struct.unpack_from("<II", data, cmds[0x32] + 8) == VERSION
    section = cmds[0x19] + 72
    assert data[section:section + 7] == b"__text\0"
    assert data[section + 16:section + 23] == b"__TEXT\0"
    size, text, align, reloc, count = struct.unpack_from("<Q4I", data, section + 40)
    assert align == 4 and text % 16 == 0 and count == (5 if ARM else 4)
    sym, n, strings, length = struct.unpack_from("<4I", data, cmds[2] + 8)
    assert n == 9 and strings + length == len(data)
    assert struct.unpack_from("<6I", data, cmds[11] + 8) == (0, 0, 0, 8, 8, 1)
    symbols = []
    for i in range(n):
        index, flags, address = struct.unpack_from("<IIQ", data, sym + 16 * i)
        name = data[strings + index:].split(b"\0", 1)[0]
        assert flags == [0x10F, 0x10F, 0x10F, 0x30F, 0x30F, 0x40F, 0x40F, 0x50F, 1][i]
        if i < 3:
            assert address % 16 == 0 and address < size
        symbols.append((name, address))
    assert [name for name, _ in symbols] == [
        b"_combine", b"_add_words", b"_get_lookup", b"_seed", b"_large_lookup", b"_change_me", b"_static_links", b"_zero_buffer", b"_adjust"]
    assert symbols[4][1] == symbols[3][1] + 32
    for i, label, segment, length, power, index in (
            (2, b"__const", b"__TEXT", 33, 5, 3),
            (3, b"__data", b"__DATA", 32, 3, 5),
            (4, b"__bss", b"__DATA", 65536, 6, 7)):
        name, group, addr, span, off, align, fixes, total, flags = struct.unpack_from(
            "<16s16s2Q5I", data, section + i * 80)
        assert (name.rstrip(b"\0"), group.rstrip(b"\0")) == (label, segment)
        assert (addr, span, align) == (symbols[index][1], length, power)
        assert addr % (1 << power) == 0
        assert (off, flags) == ((0, 1) if i == 4 else (text + addr, 0))
        if i == 3:
            assert symbols[6][1] == addr + 8
            assert struct.unpack_from("<3Q", data, off + 8) == (9, 0, 0)
            assert total == 3
            for j, index in enumerate([5, 2, 7]):
                assert struct.unpack_from("<II", data, fixes + 8*j) == (24 - 8*j, 0x0E000000 | index)
    assert len(data) < 4096
    # Verify compact-unwind records, including section-relative
    # references, actual function lengths and the frame instructions.
    unwind = section + 80
    assert data[unwind:unwind+20] == b"__compact_unwind__LD"
    addr, length, off, power, fixes, total, flags = struct.unpack_from("<2Q5I", data, unwind + 32)
    assert (addr, length, off, power, fixes, total, flags) == (
        (size + 7) & -8, 96, text + addr, 3, reloc + count * 8, 3, 0x02000000)
    for i, (_, start) in enumerate(symbols[:3]):
        record = struct.unpack_from("<QIIQQ", data, off + i * 32)
        mode = 0x04000000 if ARM else 0x01000000
        mode |= saves(data[text + start:text + start + record[1]], ARM)
        assert record == (start, record[1], mode, 0, 0)
        assert struct.unpack_from("<II", data, fixes + (2-i) * 8) == (32*i, 0x06000001)
        end = start + record[1]
        assert start < end <= (symbols[i + 1][1] if i < 2 else size)
        if ARM:
            assert struct.unpack_from("<2I", data, text + start) == (0xA9BF7BFD, 0x910003FD)
            assert struct.unpack_from("<2I", data, text + end - 8) == (0xA8C17BFD, 0xD65F03C0)
        else:
            assert data[text + start:text + start + 4] == bytes.fromhex("55 48 89 e5")
            assert data[text + end - 2:text + end] == bytes.fromhex("5d c3")
    previous = size
    kinds = [0x6C000004, 0x5D000004] if ARM else [0x3D000004]
    for kind in kinds:
        offset, info = struct.unpack_from("<II", data, reloc)
        assert info == kind and symbols[2][1] <= offset <= previous - 4
        reloc += 8
        previous = offset
    previous = symbols[1][1]
    for i, target in enumerate([8, 1, 8]):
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
    if PLATFORM != "macos":
        build = dict(commands(data, 2))[0x32]
        assert struct.unpack_from("<II", data, build + 8) == VERSION
    for tag, pos in commands(data, 2):
        if tag == 0x19:
            name, addr, length, offset, size = struct.unpack_from("<16s4Q", data, pos + 8)
            if name.rstrip(b"\0") in (b"__TEXT", b"__DATA", b"__DATA_CONST") and length:
                cpu.mem_map(addr, (length + 4095) & -4096)
                cpu.mem_write(addr, data[offset:offset + size])
                if name.rstrip(b"\0") == b"__TEXT":
                    base = addr - offset
        elif tag == 0x80000028:  # LC_MAIN
            entry, = struct.unpack_from("<Q", data, pos + 8)
    assert base is not None and entry is not None
    assert b"__unwind_info" in data[:struct.unpack_from("<I", data, 20)[0] + 32]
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
            cpu.reg_write(x86.UC_X86_REG_RBP, 0x12345670)
        cpu.reg_write(first, a)
        cpu.reg_write(second, b)
        # Bound runaway execution across the combined C, adapter and vector fixtures.
        cpu.emu_start(base + entry, top, count=8192)
        assert cpu.reg_read(pc) == top
        assert cpu.reg_read(sp) == top
        if ARM:
            assert cpu.reg_read(arm.UC_ARM64_REG_X18) == 0x13579BDF
            assert cpu.reg_read(arm.UC_ARM64_REG_X29) == 0x12345670
        else:
            assert cpu.reg_read(x86.UC_X86_REG_RBP) == 0x12345670
        expected = (3 * (3 * a + (b ^ 13) + b) + (a ^ 13)) ^ (b + 1)
        assert cpu.reg_read(result) == expected & mask, (a, b, cpu.reg_read(result))
    print(f"{PLATFORM} {ARCH} Mach-O linked C calls passed for {len(cases)} inputs")


inspect(Path(sys.argv[1]).read_bytes())
execute(Path(sys.argv[2]).read_bytes())
