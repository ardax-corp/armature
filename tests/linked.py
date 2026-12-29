"""Execute a statically linked C caller and Armature exports together."""
from pathlib import Path
import random
import struct
import sys

import unicorn as u
from unicorn import riscv_const as rv, arm64_const as arm, x86_const as x86

TOP = 0x70000000
STOP = TOP + 4096
MASK = (1 << 64) - 1


def check_relocations(path, machine):
    """Check the input records before the linker consumes or relaxes them."""
    data = path.read_bytes()
    headers = struct.unpack_from("<Q", data, 40)[0]
    stride, count, names = struct.unpack_from("<HHH", data, 58)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, headers + i * stride)
                for i in range(count)]

    def section_bytes(index):
        start, size = sections[index][4:6]
        return data[start:start + size]

    def name(index, offset):
        return section_bytes(index)[offset:].split(b"\0", 1)[0].decode()

    by_name = {name(names, entry[0]): i for i, entry in enumerate(sections)}
    rela = by_name[".rela.text"]
    symtab = by_name[".symtab"]
    text = by_name[".text"]
    assert sections[rela][1] == 4
    assert sections[rela][6:] == (symtab, text, 8, 24)
    strings = sections[symtab][6]
    symbols = [(name(strings, key), index, start, size)
               for key, _, _, index, start, size in
               struct.iter_unpack("<IBBHQQ", section_bytes(symtab))]
    assert [s for s, index, _, _ in symbols if not index] == ["", "external_mix"]
    functions = {s: (start, size) for s, index, start, size in symbols if index == text}
    kind, addend, width = {62: (4, -4, 4), 183: (283, 0, 4), 243: (19, 0, 8)}[machine]
    records = list(struct.iter_unpack("<QIIq", section_bytes(rela)))
    expected = [("walk", "external_mix"), ("walk", "step"), ("step", "walk")]
    assert len(records) == len(expected)
    for (offset, number, symbol, delta), (caller, callee) in zip(records, expected):
        start, size = functions[caller]
        assert start <= offset <= start + size - width
        assert (number, symbols[symbol][0], delta) == (kind, callee, addend)


def load(cpu, path, machine):
    elf = path.read_bytes()
    assert elf[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<HH", elf, 16) == (2, machine)
    entry, headers = struct.unpack_from("<QQ", elf, 24)
    stride, count = struct.unpack_from("<HH", elf, 54)
    mapped = set()
    for i in range(count):
        kind, _, offset, addr, _, size, mem_size = struct.unpack_from(
            "<IIQQQQQ", elf, headers + i * stride)
        if kind != 1:  # PT_LOAD
            continue
        for page in range(addr & -4096, addr + mem_size, 4096):
            if page not in mapped:
                cpu.mem_map(page, 4096)
                mapped.add(page)
        cpu.mem_write(addr, elf[offset:offset + size])
    return entry


def check(arch):
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        x, y = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI
        result, sp, pc = x86.UC_X86_REG_RAX, x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
        machine = 62
    elif arch == "riscv64":
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        x, y = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1
        result, sp, pc = x, rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
        machine = 243
    else:
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        x, y = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1
        result, sp, pc = x, arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
        machine = 183
    check_relocations(Path(sys.argv[1]) / (arch + "-module.o"), machine)
    entry = load(cpu, Path(sys.argv[1]) / (arch + "-linked"), machine)
    cpu.mem_map(TOP - 4096, 12288)
    rng = random.Random(42)
    cases = [(0, 0), (MASK, 1), (1, MASK), (1 << 63, 1 << 63)]
    cases.extend((rng.getrandbits(64), rng.getrandbits(64)) for _ in range(512))
    for a, b in cases:
        cpu.reg_write(x, a)
        cpu.reg_write(y, b)
        if arch == "x86_64":
            cpu.reg_write(sp, TOP - 8)
            cpu.mem_write(TOP - 8, struct.pack("<Q", STOP))
        else:
            cpu.reg_write(sp, TOP)
            cpu.reg_write(rv.UC_RISCV_REG_RA if arch == "riscv64" else arm.UC_ARM64_REG_LR, STOP)
        try:
            cpu.emu_start(entry, STOP, count=1024)
        except u.UcError as error:
            address = cpu.reg_read(pc)
            try:
                code = cpu.mem_read(address, 4).hex()
            except u.UcError:
                code = "unmapped"
            raise AssertionError(
                f"{arch} linked C call failed at {address:#x} with bytes {code}, "
                f"a={a:#x}, b={b:#x}"
            ) from error
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert cpu.reg_read(result) == (((a + b) & MASK) ^ max(a, b)), (arch, a, b)
    print(arch, len(cases), "linked C executions passed")


check("x86_64")
check("aarch64")
check("riscv64")
