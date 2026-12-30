"""Inspect COFF fixups and execute the freestanding linked PE32+ image."""
from pathlib import Path
import random
import struct
import sys

from unicorn import UC_HOOK_MEM_READ, Uc, UC_ARCH_X86, UC_MODE_64
from unicorn import x86_const as x86


def inspect(data):
    machine, sections, stamp, symbols, count, opt, flags = struct.unpack_from("<HHIIIHH", data)
    assert (machine, sections, stamp, count, opt, flags) == (0x8664, 1, 0, 3, 0, 0)
    name, _, _, size, text, reloc, _, n, _, attr = struct.unpack_from("<8s6I2HI", data, 20)
    assert name == b".text\0\0\0" and attr == 0x60500020
    assert n == 3 and reloc == text + size and symbols == reloc + 10 * n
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
    cpu.mem_map(base, size)
    for i in range(n):
        addr, size, start = struct.unpack_from("<III", data, opt + length + i * 40 + 12)
        if size:
            cpu.mem_write(base + addr, data[start:start + size])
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
    print(f"Win64 linked C calls passed for {len(cases)} inputs")


inspect(Path(sys.argv[1]).read_bytes())
execute(Path(sys.argv[2]).read_bytes())
