"""Inspect COFF fixups and execute the freestanding linked PE32+ image."""
from pathlib import Path
import random
import struct
import sys

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, Uc, UC_ARCH_X86, UC_MODE_64
from unicorn import x86_const as x86


def saved_bytes(info):
    """The size of the register saves above RBP, or None for a leaf."""
    version, prologue, count, frame = info[:4]
    if version != 1 or frame != 5:
        return None
    # Codes come in reverse. The prologue starts with a push of RBP. It sets
    # RBP below the saved registers and stores XMM registers only after that.
    codes = [(info[i], info[i + 1]) for i in range(4, 4 + 2 * count, 2)]
    assert codes[-1] == (1, 0x50) and codes[0][0] == prologue, codes
    depth, i, framed = 0, 0, False
    while i < len(codes) - 1:
        operation, operand = codes[i][1] & 15, codes[i][1] >> 4
        if operation == 0:
            depth += 8
        elif operation == 2:
            depth += 8 * operand + 8
        elif operation == 8:
            assert not framed, codes
            i += 1  # The offset of a saved XMM register.
        else:
            assert operation == 3 and not depth, codes
            framed = True
        i += 1
    assert framed, codes
    return depth


def inspect(data):
    machine, sections, stamp, symbols, count, opt, flags = struct.unpack_from("<HHIIIHH", data)
    assert (machine, sections, stamp, count, opt, flags) == (0x8664, 3, 0, 4, 0, 0)
    name, _, _, size, text, reloc, _, n, _, attr = struct.unpack_from("<8s6I2HI", data, 20)
    assert name == b".text\0\0\0" and attr == 0x60500020
    assert n == 3 and text == 140 and reloc == text + size
    # The first function saves two registers, so it has a record of its own.
    for offset, label, length, fields in [(60, b".xdata", 20, 0), (100, b".pdata", 24, 6)]:
        name, _, _, raw, start, fixes, _, total, _, flags = struct.unpack_from("<8s6I2HI", data, offset)
        assert name.rstrip(b"\0") == label and flags == 0x40300040
        assert (raw, total) == (length, fields)
    assert symbols == fixes + 60 and fixes == start + 24
    for i, target in enumerate([0, 0, 3, 1, 1, 3]):
        assert struct.unpack_from("<IIH", data, fixes + 10 * i) == (4 * i, target, 3)
    strings = symbols + count * 18
    assert strings + struct.unpack_from("<I", data, strings)[0] == len(data)
    for i, expected in enumerate([b"combine", b"add_words", b"adjust_value"]):
        name, value, section, kind, storage, aux = struct.unpack_from(
            "<8sIhHBB", data, symbols + 18 * i)
        if name[:4] == bytes(4):
            pos = strings + struct.unpack_from("<I", name, 4)[0]
            name = data[pos:].split(b"\0", 1)[0]
        assert name.rstrip(b"\0") == expected
        assert (kind, storage, aux) == (32, 2, 0)
        assert section == (1 if i < 2 else 0)
        assert value % 16 == 0 and value < size
    previous = 0
    for i, target in enumerate([2, 1, 2]):
        site, index, kind = struct.unpack_from("<IIH", data, reloc + i * 10)
        assert (index, kind) == (target, 4)
        assert previous < site <= size - 4
        assert data[text + site - 1:text + site + 4] == b"\xe8\0\0\0\0"
        previous = site + 3


def inspect_storage(data):
    _, sections, _, symbols, count = struct.unpack_from("<HHIII", data)
    assert sections == 6 and len(data) < 65536
    for i, label, size, flags in [(3, b".rdata", 33, 0x40600040),
                                  (4, b".bss", 65536, 0xC0700080),
                                  (5, b".data", 32, 0xC0400040)]:
        name, _, _, length, start, fixes, _, total, _, attr = struct.unpack_from("<8s6I2HI", data, 20 + i * 40)
        assert (name.rstrip(b"\0"), length, attr) == (label, size, flags)
        assert (start == 0) == (i == 4)
        if i == 5:
            assert (fixes, total) == (start + length, 3)
            assert struct.unpack_from("<3Q", data, start + 8) == (9, 0, 0)
            strings = symbols + count * 18
            for j, expected in enumerate([b"zero_buffer", b"get_lookup", b"change_me"]):
                offset, index, kind = struct.unpack_from("<IIH", data, fixes + j * 10)
                assert (offset, kind) == (8 + 8*j, 1) and index < count
                zero, name = struct.unpack_from("<II", data, symbols + index * 18)
                assert zero == 0 and data[strings + name:].split(b"\0", 1)[0] == expected
    objects = [struct.unpack_from("<IhHBB", data, symbols + i * 18 + 8) for i in range(count)]
    assert [entry for entry in objects if entry[1] >= 4] == [
        (0, 4, 0, 2, 0), (32, 4, 0, 2, 0), (0, 5, 0, 2, 0), (0, 6, 0, 2, 0), (8, 6, 0, 2, 0)]


def execute(data):
    pe, = struct.unpack_from("<I", data, 60)
    assert data[pe:pe + 4] == b"PE\0\0"
    arch, n, _, _, _, length, _ = struct.unpack_from("<HHIIIHH", data, pe + 4)
    opt = pe + 24
    assert arch == 0x8664 and struct.unpack_from("<H", data, opt)[0] == 0x20B
    entry, = struct.unpack_from("<I", data, opt + 16)
    base, = struct.unpack_from("<Q", data, opt + 24)
    size, = struct.unpack_from("<I", data, opt + 56)
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    image_size = size
    cpu.mem_map(base, size)
    for i in range(n):
        addr, size, start = struct.unpack_from("<III", data, opt + length + i * 40 + 12)
        if size:
            cpu.mem_write(base + addr, data[start:start + size])
    # IMAGE_DIRECTORY_ENTRY_EXCEPTION. Check linked ranges, including
    # the end addends, then walk two live frames at add_words + 4.
    table, length = struct.unpack_from("<II", data, opt + 112 + 3 * 8)
    frames = []
    last = 0
    for begin, end, info in struct.iter_unpack("<III", cpu.mem_read(base + table, length)):
        assert last <= begin < end
        last = end
        saved = saved_bytes(cpu.mem_read(base + info, 64))
        if saved is not None:
            start = cpu.mem_read(base + begin, 4)
            assert start[0] == 0x55 and (saved or start == bytes.fromhex("55 48 89 e5"))
            assert cpu.mem_read(base + end - 2, 2) == bytes.fromhex("5d c3")
            frames.append((base + begin, base + end, saved))
    # The adapters add three group definitions, series, two memory,
    # three atomic callers and eighteen functions exercising pair results.
    # Four inline kernels, three callback adapters and five typed vector
    # callers have frames. The by-value leaves have none.
    assert len(frames) == (60 if "--adapter" in sys.argv else 33)
    outer, inner = frames[:2]
    walked = []
    def walk(cpu, addr, size, data):
        bp = cpu.reg_read(x86.UC_X86_REG_RBP)
        assert bp == cpu.reg_read(x86.UC_X86_REG_RSP)
        parent, pc = struct.unpack("<QQ", cpu.mem_read(bp, 16))
        assert outer[0] < pc < outer[1] and parent > bp + 32
        # Resolve the suspended caller's direct call independently.
        assert cpu.mem_read(pc - 5, 1) == bytes([0xe8])
        assert pc + struct.unpack("<i", cpu.mem_read(pc - 4, 4))[0] == inner[0]
        _, caller = struct.unpack("<QQ", cpu.mem_read(parent + outer[2], 16))
        assert base <= caller < base + image_size
        walked.append(pc)

    cpu.hook_add(UC_HOOK_CODE, walk, begin=inner[0] + 4, end=inner[0] + 4)
    top = 0x70000000
    cpu.mem_map(top - 0x8000, 0x9000)
    rng = random.Random(42)
    mask = (1 << 64) - 1
    cases = [(0, 0), (mask, 1), (1, mask), (1 << 63, 42)]
    cases += [(rng.getrandbits(64), rng.getrandbits(64)) for _ in range(128)]
    preserved = {}
    for name in ["RBX", "RBP", "RSI", "RDI", "R12", "R13", "R14", "R15"]:
        preserved[getattr(x86, "UC_X86_REG_" + name)] = rng.getrandbits(64)
    for i in range(6, 16):
        preserved[getattr(x86, f"UC_X86_REG_XMM{i}")] = rng.getrandbits(128)
    for reg, value in preserved.items():
        cpu.reg_write(reg, value)
    # Observe actual reads below the unadjusted stack pointer on the
    # first run. A sparse local near the old RSP would miss the guard.
    probes = []
    def observe(cpu, access, address, size, value, data):
        depth = cpu.reg_read(x86.UC_X86_REG_RSP) - address
        if depth >= 2048 and size == 4:
            probes.append(depth)

    hook = cpu.hook_add(UC_HOOK_MEM_READ, observe, begin=top - 0x8000, end=top)
    for a, b in cases:
        cpu.mem_write(top - 40, struct.pack("<Q", top))
        cpu.reg_write(x86.UC_X86_REG_RSP, top - 40)
        cpu.reg_write(x86.UC_X86_REG_RCX, a)
        cpu.reg_write(x86.UC_X86_REG_RDX, b)
        cpu.emu_start(base + entry, top, count=16384)
        if hook is not None:
            cpu.hook_del(hook)
            hook = None
            assert probes == [2048, 4080], probes
        assert cpu.reg_read(x86.UC_X86_REG_RIP) == top
        assert cpu.reg_read(x86.UC_X86_REG_RSP) == top - 32
        expected = 3 * (3 * a + (b ^ 13) + b) + (a ^ 13)
        assert cpu.reg_read(x86.UC_X86_REG_RAX) == expected & mask, (a, b, cpu.reg_read(x86.UC_X86_REG_RAX))
        for reg, value in preserved.items():
            assert cpu.reg_read(reg) == value, (reg, value)
    assert len(walked) == len(cases)
    print(f"Win64 linked C calls passed for {len(cases)} inputs")


inspect(Path(sys.argv[1]).read_bytes())
inspect_storage(Path(sys.argv[3]).read_bytes())
execute(Path(sys.argv[2]).read_bytes())
