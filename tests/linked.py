"""Execute a statically linked C caller and Armature exports together."""
from pathlib import Path
import math
import random
import struct
import subprocess
import sys

import unicorn as u
from unicorn import riscv_const as rv, arm64_const as arm, x86_const as x86

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "testing"))
import floating_check as fp

TOP = 0x70000000
STOP = TOP + 4096
MASK = (1 << 64) - 1


def check_sections(path, machine, storage=False):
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
    if storage:
        assert len(data) < 4096
        for label, kind, flags, size, alignment in (
                (".rodata", 1, 2, 35, 32), (".data", 1, 3, 48, 8), (".bss", 8, 3, 65540, 64)):
            section = sections[by_name[label]]
            assert section[1:3] == (kind, flags)
            assert section[4] % alignment == 0
            assert section[5] == size and section[8] == alignment
        records = list(struct.iter_unpack("<IBBHQQ", section_bytes(symtab)))
        assert {s: (index, pos, size) for (s, index, pos, size), record in zip(symbols, records)
                if record[1] == 0x11} == {
            "prefix": (by_name[".rodata"], 0, 1),
            "lookup_table": (by_name[".rodata"], 32, 3),
            "counter": (by_name[".data"], 0, 4),
            "links": (by_name[".data"], 8, 40),
            "workspace_bytes": (by_name[".bss"], 0, 65536),
            "status_word": (by_name[".bss"], 65536, 4),
        }
        # No undefined symbol has a type, also one that is called: its definition
        # says whether it is data, a function or a resolver (STT_GNU_IFUNC).
        imports = {s: record[1] for (s, index, _, _), record in zip(symbols, records)
                   if s and not index}
        assert imports == {"increment": 0x10, "update_counter": 0x10, "external_word": 0x10}
        pointers = by_name[".rela.data"]
        assert sections[pointers][6:] == (symtab, by_name[".data"], 8, 24)
        absolute = {62: 1, 183: 257, 243: 2}[machine]
        assert [(site, kind, symbols[idx][0], delta) for site, kind, idx, delta in
                struct.iter_unpack("<QIIq", section_bytes(pointers))] == [
            (16, absolute, "lookup_table", 1), (24, absolute, "status_word", 0),
            (32, absolute, "get_table", 0), (40, absolute, "external_word", 0)]
        assert section_bytes(by_name[".data"])[16:] == bytes(32)
        fixes = list(struct.iter_unpack("<QIIq", section_bytes(rela)))
        high = {62: 9, 183: 311, 243: 20}[machine]
        refs = []
        for i, (site, kind, symbol, addend) in enumerate(fixes):
            if kind != high:
                continue
            refs.append(symbols[symbol][0])
            assert addend == (-4 if machine == 62 else 0)
            if machine == 183:
                assert fixes[i + 1] == (site + 4, 312, symbol, 0)
            if machine == 243:
                anchor = fixes[i + 1][2]
                assert fixes[i + 1] == (site + 4, 24, anchor, 0)
                assert symbols[anchor][1:] == (text, site, 0)
                assert records[anchor][1] == 0
        assert refs == ["counter", "increment", "status_word", "lookup_table", "update_counter"]
        for label, target in ((".rela.eh_frame", ".eh_frame"),
                              (".rela.debug_info", ".debug_info"),
                              (".rela.debug_line", ".debug_line")):
            assert sections[by_name[label]][6:8] == (symtab, by_name[target])
        return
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


def registers(arch):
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
    return cpu, x, y, result, sp, pc, machine


def prepare(cpu, arch, sp):
    if arch == "x86_64":
        cpu.reg_write(sp, TOP - 8)
        cpu.mem_write(TOP - 8, struct.pack("<Q", STOP))
    else:
        cpu.reg_write(sp, TOP)
        cpu.reg_write(rv.UC_RISCV_REG_RA if arch == "riscv64" else arm.UC_ARM64_REG_LR, STOP)


def check_c_entry(arch, example, symbol=None):
    cpu, _, _, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / f"{arch}-{example}-linked"
    entry = load(cpu, path, machine)
    if symbol:
        entry = function_symbols(path)[symbol]
    cpu.mem_map(TOP - 8192, 16384)
    if arch == "riscv64":
        # Set mstatus.FS for the F and D instructions.
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
    prepare(cpu, arch, sp)
    # Records runs both explicit and automatic scratch paths for each layout.
    limit = 16384 if example == "records" else 8192
    try:
        cpu.emu_start(entry, STOP, count=limit)
    except u.UcError as error:
        address = cpu.reg_read(pc)
        raise AssertionError(f"{arch} {example} call failed at {address:#x} "
                             f"({cpu.mem_read(address, 4).hex()})") from error
    assert cpu.reg_read(pc) == STOP, (arch, example, "instruction limit", limit, hex(cpu.reg_read(pc)))
    assert cpu.reg_read(sp) == TOP, (arch, example, "unbalanced stack", hex(cpu.reg_read(sp)))
    line = cpu.reg_read(result)
    assert line == 0, (arch, f"tests/{example}.c", line)
    print(arch, f"linked {symbol or example} C calls passed")


def function_symbols(path):
    table = subprocess.check_output(["readelf", "-Ws", path], text=True)
    return {row[-1]: int(row[1], 16) for row in map(str.split, table.splitlines())
            if len(row) == 8 and row[3] == "FUNC"}


def check_records(arch):
    """C may leave arbitrary padding. Repacking must zero it in both directions."""
    cpu, x, y, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-records-linked")
    load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    symbols = function_symbols(path)
    if arch == "aarch64":
        import capstone as cs
        decoder = cs.Cs(cs.CS_ARCH_ARM64, 0)
        # A broadcast needs n-1 copies. The four-way rotation needs a
        # scratch register to break the cycle. Neither needs a frame.
        for name, moves in (("repeat_hfa3", 2), ("repeat_hfa4", 3), ("rotate_hfa", 5)):
            start = symbols[name]
            code = cpu.mem_read(start, (moves + 1) * 4)
            ops = [ins.mnemonic for ins in decoder.disasm(code, start)]
            assert ops == ["fmov"] * moves + ["ret"], (name, ops)
        print(arch, "double aggregate broadcasts and rotation use registers only")
    if arch == "riscv64":
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
        for tag in [0, 0x7fffffff, 0x80000000, 0xffffffff]:
            prepare(cpu, arch, sp)
            cpu.reg_write(x, 0x1234567800000000 | tag)
            cpu.reg_write(rv.UC_RISCV_REG_F10, 0xffffffff3f800000)
            cpu.emu_start(symbols["signed_tag"], STOP, count=100)
            assert cpu.reg_read(pc) == STOP
            assert cpu.reg_read(result) == (tag if tag < 2**31 else 0xffffffff00000000 | tag)
    callee = symbols["external_tag"]
    ret = {"x86_64": b"\xc3", "aarch64": struct.pack("<I", 0xd65f03c0),
           "riscv64": struct.pack("<I", 0x8067)}[arch]
    # Call a factory with no visible parameters. Overwrite the integer
    # result on ABIs where returning the buffer address is optional.
    factory = symbols["external_triple"]
    storage = TOP + 128
    def fill(uc, address, length, data):
        loc = arm.UC_ARM64_REG_X8 if arch == "aarch64" else x
        assert uc.reg_read(loc) == storage
        uc.mem_write(storage, bytes(range(24)))
        uc.reg_write(result, storage if arch == "x86_64" else 0xbad)
        if arch == "aarch64":
            uc.reg_write(loc, 0xdead)

    cpu.mem_write(factory, ret)
    cpu.hook_add(u.UC_HOOK_CODE, fill, begin=factory, end=factory)
    prepare(cpu, arch, sp)
    cpu.reg_write(x, storage)
    cpu.reg_write(y, factory)
    cpu.emu_start(symbols["fill_result"], STOP, count=256)
    assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
    assert cpu.mem_read(storage, 24) == bytes(range(24))
    assert cpu.reg_read(result) == storage
    offset = 24 if arch == "x86_64" else 0

    def adjusted(raw, toggle):
        active, delta, value = struct.unpack("<BxhI", raw)
        return struct.pack("<BxhI", active ^ toggle, delta, (value + delta) & 0xffffffff)

    def callback(uc, address, length, data):
        ninth = uc.reg_read(sp) + offset
        assert uc.mem_read(ninth, 8) == adjusted(request, 1)
        uc.reg_write(result, int.from_bytes(reply, "little"))
        calls.append(address)

    cpu.mem_write(callee, ret)
    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=callee, end=callee)
    rng = random.Random(351)
    for i in range(128):
        request = bytes([i & 1, 0xff]) + rng.randbytes(6)
        reply = bytes([(i >> 1) & 1, 0xa5]) + rng.randbytes(6)
        calls = []
        prepare(cpu, arch, sp)
        cpu.mem_write(cpu.reg_read(sp) + offset, request)
        cpu.emu_start(symbols["apply_tag"], STOP, count=512)
        assert calls == [callee] and cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert cpu.reg_read(result) == int.from_bytes(adjusted(reply, 0), "little")
        prepare(cpu, arch, sp)
        cpu.reg_write(x, int.from_bytes(request, "little"))
        cpu.emu_start(symbols["reverse_trio"], STOP, count=256)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert cpu.reg_read(result) == int.from_bytes(request[:3], "big")
    print(arch, "256 by-value struct padding checks passed")


def check_flags(arch):
    """Poison unspecified bits at both boundaries, including the ninth argument."""
    cpu, x, y, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-floating-linked")
    load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    symbols = function_symbols(path)
    if arch == "riscv64":
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
    ret = {"x86_64": b"\xc3", "aarch64": struct.pack("<I", 0xd65f03c0),
           "riscv64": struct.pack("<I", 0x8067)}[arch]
    poison = 0 if arch == "riscv64" else 0xdeadbeefdeadbe00
    ninth = TOP + (16 if arch == "x86_64" else 0)

    def callback(uc, address, length, data):
        assert address == callee
        assert uc.reg_read(x) & 0xffffffff == a
        assert uc.reg_read(y) & 0xffffffff == b
        calls.append(address)
        uc.reg_write(result, poison | reply)

    for wrapper, probe in (("invoke_flags", "flag_probe"), ("mixed_flags", "flag_mixed")):
        callee = symbols[probe]
        cpu.mem_write(callee, ret)
        cpu.hook_add(u.UC_HOOK_CODE, callback, begin=callee, end=callee)
        for bits in range(8):
            a, b, reply = bits & 1, (bits >> 1) & 1, bits >> 2
            calls = []
            prepare(cpu, arch, sp)
            cpu.reg_write(x, poison | a)
            cpu.mem_write(ninth, struct.pack("<QQ", poison | b, callee))
            cpu.emu_start(symbols[wrapper], STOP, count=256)
            assert calls == [callee] and cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
            assert cpu.reg_read(result) & 0xffffffff == reply, (arch, wrapper, bits)
    print(arch, "16 Boolean register, stack and callback checks passed")


def check_rotation(arch):
    """Integer and floating-point cycles must preserve every payload bit."""
    cpu, x, y, _, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-floating-linked")
    load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    entry = function_symbols(path)["rotate_arrays"]
    if arch == "riscv64":
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
    count = {"x86_64": x86.UC_X86_REG_RDX, "aarch64": arm.UC_ARM64_REG_X2,
             "riscv64": rv.UC_RISCV_REG_A2}[arch]
    rng = random.Random(761)
    for turns in range(34):
        words = [rng.getrandbits(64) for _ in range(32)]
        floats = [0x80000000, 0x7f801234, 0xffc12345, 1]
        floats.extend(rng.getrandbits(32) for _ in range(28))
        for ptr, addr, fmt, items in ((x, TOP + 256, "<32Q", words),
                                      (y, TOP + 512, "<32I", floats)):
            cpu.reg_write(ptr, addr)
            cpu.mem_write(addr, struct.pack(fmt, *items))
        cpu.reg_write(count, turns)
        prepare(cpu, arch, sp)
        cpu.emu_start(entry, STOP, count=16384)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        n = turns % 32
        assert cpu.mem_read(TOP + 256, 256) == struct.pack("<32Q", *(words[n:] + words[:n]))
        assert cpu.mem_read(TOP + 512, 128) == struct.pack("<32I", *(floats[n:] + floats[:n]))
    print(arch, "34 mixed graph rotations passed")


def check_mixed_clobbers(arch):
    """Stress the two spill banks independently of the C compiler's register choices."""
    cpu, x, y, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-floating-linked")
    load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    symbols = function_symbols(path)
    first, second = symbols["fraction_value"], symbols["whole_value"]
    if arch == "x86_64":
        gp = [getattr(x86, "UC_X86_REG_" + r)
              for r in ("RAX", "RDI", "RSI", "RCX", "RDX", "R8", "R9", "R10", "R11")]
        f0 = arg = x86.UC_X86_REG_XMM0
        volatile = set(range(16))
        preserved = []
        ret = b"\xc3"
    elif arch == "aarch64":
        gp = [arm.UC_ARM64_REG_X0 + i for i in range(18)]
        f0 = arg = arm.UC_ARM64_REG_Q0
        volatile = set(range(32)) - set(range(8, 16))
        preserved = list(range(8, 16))
        ret = struct.pack("<I", 0xd65f03c0)
    else:
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
        gp = [rv.UC_RISCV_REG_A0 + i for i in range(8)]
        gp += [getattr(rv, f"UC_RISCV_REG_T{i}") for i in range(7)]
        f0, arg = rv.UC_RISCV_REG_F0, rv.UC_RISCV_REG_F10
        volatile = set(range(8)) | set(range(10, 18)) | set(range(28, 32))
        preserved = sorted(set(range(32)) - volatile)
        ret = struct.pack("<I", 0x8067)

    def callback(uc, address, length, data):
        assert address == (first, second)[len(calls)]
        calls.append(address)
        assert (uc.reg_read(sp) + (8 if arch == "x86_64" else 0)) % 16 == 0
        assert uc.reg_read(x) == uc.reg_read(y) == values[-1]
        for i, v in enumerate((values[-1], values[-1], values[-2])):
            assert uc.reg_read(arg + i) & 0xffffffff == int.from_bytes(struct.pack("<f", v), "little")
        for r in gp:
            uc.reg_write(r, 0xdeadbeefdeadbeef)
        for i in volatile:
            uc.reg_write(f0 + i, 0x7ff800007fc00000)
        if address == first:
            uc.reg_write(arg, 0xffffffff3f000000)  # boxed 0.5f
        else:
            uc.reg_write(result, 5)

    # Replace only the two callees in this fresh emulator with return stubs.
    for address in (first, second):
        cpu.mem_write(address, ret)
        cpu.hook_add(u.UC_HOOK_CODE, callback, begin=address, end=address)
    rng = random.Random(168)
    for _ in range(64):
        calls = []
        values = [rng.randrange(1, 10000) for _ in range(32)]
        cpu.mem_write(TOP + 256, struct.pack("<32Q", *values))
        cpu.reg_write(x, TOP + 256)
        for i in preserved:
            cpu.reg_write(f0 + i, 0x4000000000000000 + i)
        prepare(cpu, arch, sp)
        cpu.emu_start(symbols["call_pressure"], STOP, count=2048)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
        assert calls == [first, second]
        assert all(cpu.reg_read(f0 + i) & MASK == 0x4000000000000000 + i for i in preserved)
        expected = 2 * sum(values) + 5.5
        assert cpu.reg_read(arg) & MASK == int.from_bytes(struct.pack("<d", expected), "little")
    print(arch, "64 mixed callback clobber checks passed")


def check_sites(arch):
    cpu, x, y, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-traps-linked")
    load(cpu, path, machine)
    symbols = function_symbols(path)
    cpu.mem_map(TOP - 4096, 12288)
    observed = []

    def observe(cpu, address, size, data):
        observed.append((cpu.reg_read(x), cpu.reg_read(y)))
        cpu.emu_stop()

    addr = symbols["observe"]
    cpu.hook_add(u.UC_HOOK_CODE, observe, begin=addr, end=addr)
    maximum = (1 << 63) - 1
    for name, a, b, expected in [
            ("sum", maximum, 1, (1, 0)), ("sum", 5, MASK, 4),
            ("divide", 1, 0, (2, 1)), ("divide", 1 << 63, MASK, (1, 1)),
            ("divide", 1 << 63, 2, 3 << 62), ("series", maximum, 1, (1, 3)),
            ("series", maximum // 3, 2, (1, 5)), ("series", 5, 2, 53),
            ("left_shift", 2, 64, (4, 6)), ("left_shift", 2, MASK, (4, 6)),
            ("left_shift", 1, 63, 1 << 63)]:
        observed.clear()
        prepare(cpu, arch, sp)
        cpu.reg_write(x, a)
        cpu.reg_write(y, b)
        cpu.emu_start(symbols[name], STOP, count=4096)
        if isinstance(expected, tuple):
            assert observed == [expected], (arch, name, observed)
        else:
            assert not observed and cpu.reg_read(pc) == STOP, (arch, name, observed)
            assert cpu.reg_read(result) == expected, (arch, name, a, b)
    print(arch, "located trap handlers received the expected reason and source site")


def check_traps(arch):
    cpu, x, y, result, sp, pc, machine = registers(arch)
    entry = load(cpu, Path(sys.argv[1]) / (arch + "-traps-linked"), machine)
    cpu.mem_map(TOP - 4096, 12288)
    log = TOP + 128
    opcode = bytes.fromhex({"x86_64": "0f0b", "aarch64": "000020d4",
                            "riscv64": "73001000"}[arch])
    trace = []
    cpu.hook_add(u.UC_HOOK_CODE, lambda cpu, addr, size, data: trace.append(addr))
    for count in (MASK, 0, 1, 63, 64, 65):
        trace.clear()
        prepare(cpu, arch, sp)
        initial = cpu.reg_read(sp)
        cpu.reg_write(x, log)
        cpu.reg_write(y, count)
        cpu.mem_write(log, bytes(24))
        try:
            cpu.emu_start(entry, STOP, count=128)
        except u.UcError as error:
            assert count >= 64 and error.errno in (u.UC_ERR_INSN_INVALID, u.UC_ERR_EXCEPTION)
            assert trace and cpu.mem_read(trace[-1], len(opcode)) == opcode
            assert cpu.reg_read(sp) == initial
            assert (cpu.reg_read(x), cpu.reg_read(y)) == (7, log)
            assert struct.unpack("<QQQ", cpu.mem_read(log, 24)) == (1, 0, 8)
        else:
            assert count < 64 and cpu.reg_read(pc) == STOP
            assert cpu.reg_read(sp) == TOP and cpu.reg_read(result) == 1 << count
            assert struct.unpack("<QQQ", cpu.mem_read(log, 24)) == (1, 1 << count, 0)
    print(arch, "checked shifts and returning trap handler passed")


def check(arch):
    cpu, x, y, result, sp, pc, machine = registers(arch)
    check_sections(Path(sys.argv[1]) / (arch + "-module.o"), machine)
    check_sections(Path(sys.argv[1]) / f"{arch}-data.o", machine, storage=True)
    entry = load(cpu, Path(sys.argv[1]) / (arch + "-linked"), machine)
    cpu.mem_map(TOP - 4096, 12288)
    rng = random.Random(42)
    cases = [(0, 0), (MASK, 1), (1, MASK), (1 << 63, 1 << 63)]
    cases.extend((rng.getrandbits(64), rng.getrandbits(64)) for _ in range(512))
    for a, b in cases:
        cpu.reg_write(x, a)
        cpu.reg_write(y, b)
        prepare(cpu, arch, sp)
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


def check_limbs(arch):
    import capstone as cs

    cpu, x, y, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-limbs-linked")
    entry = load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    symbols = function_symbols(path)
    z, count, isa, mode = {
        "x86_64": (x86.UC_X86_REG_RDX, x86.UC_X86_REG_RCX, cs.CS_ARCH_X86, cs.CS_MODE_64),
        "aarch64": (arm.UC_ARM64_REG_X2, arm.UC_ARM64_REG_X3, cs.CS_ARCH_ARM64, 0),
        "riscv64": (rv.UC_RISCV_REG_A2, rv.UC_RISCV_REG_A3, cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64),
    }[arch]
    assert entry == symbols["mul_step"]
    ops = []
    for ins in cs.Cs(isa, mode).disasm(cpu.mem_read(entry, 128), entry):
        ops.append(ins.mnemonic)
        if ins.mnemonic == "ret":
            break
    assert ops[-1] == "ret", ops
    if arch == "x86_64":
        assert ops.count("mul") == 1 and ops.count("adc") == 2, ops
        assert not {"cmp", "setb"}.intersection(ops), ops
    elif arch == "aarch64":
        assert ops.count("adcs") == 2, ops

    def call(name, *args):
        prepare(cpu, arch, sp)
        for reg, value in zip((x, y, z, count), args):
            cpu.reg_write(reg, value)
        cpu.emu_start(symbols[name], STOP, count=200000)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP, (arch, name)
        return cpu.reg_read(result)

    def read(addr, size):
        return int.from_bytes(cpu.mem_read(addr, size), "little")

    dst, lhs, rhs = TOP + 128, TOP + 256, TOP + 384
    for name in ("add_words", "sub_words", "mul_add_word", "div_word"):
        assert call(name, 0, 0, 0, 0) == 0
    rng = random.Random(129)
    for n in range(1, 6):
        size = 8 * n
        mask = (1 << (64 * n)) - 1
        cases = [(mask, mask), (mask, 1), (0, 1), (1, 0)]
        cases.extend((rng.getrandbits(n * 64), rng.getrandbits(n * 64)) for _ in range(12))
        for a, b in cases:
            cpu.mem_write(lhs, a.to_bytes(size, "little"))
            cpu.mem_write(rhs, b.to_bytes(size, "little"))
            assert call("add_words", dst, lhs, rhs, n) == (a + b > mask)
            assert read(dst, size) == (a + b) & mask
            assert call("sub_words", dst, lhs, rhs, n) == (a < b)
            assert read(dst, size) == (a - b) & mask
            cpu.mem_write(dst, bytes(size * 2))
            for i in range(n):
                word = (b >> (64 * i)) & MASK
                carry = call("mul_add_word", dst + 8 * i, lhs, word, n)
                cpu.mem_write(dst + size + 8 * i, struct.pack("<Q", carry))
            assert read(dst, size * 2) == a * b
            divisor = (b & MASK) or 1
            q, r = divmod(a, divisor)
            assert call("div_word", lhs, lhs, divisor, n) == r
            assert read(lhs, size) == q
    print(arch, "limb arrays passed, multiply step uses", len(ops), "instructions")


def check_vectors(arch):
    import capstone as cs

    cpu, dst, lhs, result, sp, pc, machine = registers(arch)
    path = Path(sys.argv[1]) / (arch + "-vector-linked")
    load(cpu, path, machine)
    cpu.mem_map(TOP - 8192, 16384)
    symbols = function_symbols(path)
    rhs, isa, mode = {
        "x86_64": (x86.UC_X86_REG_RDX, cs.CS_ARCH_X86, cs.CS_MODE_64),
        "aarch64": (arm.UC_ARM64_REG_X2, cs.CS_ARCH_ARM64, 0),
        "riscv64": (rv.UC_RISCV_REG_A2, cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64),
    }[arch]
    decoder = cs.Cs(isa, mode)
    rng = random.Random(681)
    count = 0
    for bits, fmt in zip((8, 16, 32, 64), "BHIQ"):
        n = 128 // bits
        lanes = struct.Struct(f"<{n}{fmt}")
        mask = (1 << bits) - 1
        for op in ("mix", "mul", "shl", "shru", "shrs", "shift_sum", "reverse", "pick"):
            name = op + str(bits)
            variants = ("", "_scalar")
            packed_name = name
            if op in ("mul", "shl", "shru", "shrs", "shift_sum") and arch != "riscv64":
                variants += ("_packed",)
                packed_name += "_packed"
            packed_shift = op in ("shl", "shru", "shrs") and arch != "riscv64"
            if packed_shift or (arch != "riscv64" and op in ("mix", "mul")):
                ops = []
                for ins in decoder.disasm(cpu.mem_read(symbols[packed_name], 512), symbols[packed_name]):
                    ops.append(ins.mnemonic)
                    if ins.mnemonic == "ret":
                        break
                assert ops[-1] == "ret", ops
                if packed_shift and arch == "x86_64" and bits == 8:
                    assert ops.count("pcmpgtb") == 3 and ops.count("pand") == 3, ops
                    if op == "shl":
                        assert "paddb" in ops, ops
                    else:
                        assert ops.count("packsswb" if op == "shrs" else "packuswb") == 3, ops
                elif packed_shift and arch == "x86_64" and bits in (16, 32):
                    suffix = "w" if bits == 16 else "d"
                    shift = {"shl": "psll", "shru": "psrl", "shrs": "psra"}[op] + suffix
                    stages = 4 if bits == 16 else 5
                    assert ops.count(shift) >= stages and ops.count("pand") == stages, ops
                elif packed_shift and arch == "x86_64":
                    # One register shift per lane, plus the immediate count mask.
                    shift = "psllq" if op == "shl" else "psrlq"
                    assert ops.count(shift) == 3 and "punpcklqdq" in ops, ops
                    if op == "shrs":
                        assert "psrad" in ops and ops.count("pxor") == 2, ops
                elif packed_shift:
                    assert ("sshl" if op == "shrs" else "ushl") in ops, ops
                elif op == "mul":
                    if arch == "x86_64":
                        assert ("pmullw" if bits <= 16 else "pmuludq") in ops, ops
                    else:
                        assert "mul" in ops, ops
                        if bits == 64:
                            assert {"umull", "uaddlp"} <= set(ops), ops
                elif arch == "x86_64":
                    suffix = {8: "b", 16: "w", 32: "d", 64: "q"}[bits]
                    assert {"padd" + suffix, "psub" + suffix, "pand", "por", "pxor"} <= set(ops), ops
                else:
                    assert {"add", "sub", "and", "orr", "eor"} <= set(ops), ops
            for i in range(48):
                a = [rng.getrandbits(bits) for _ in range(n)]
                b = [rng.getrandbits(bits) for _ in range(n)]
                if i < 4:
                    a = [mask, 0] * (n // 2)
                    b = [1] * n
                    if op.startswith("sh"):
                        b = [(bits - 1, bits, bits + 1, mask)[i]] * n
                if op == "mix":
                    expected = [(((x + y) & x) ^ ((x - y) | y)) & mask for x, y in zip(a, b)]
                elif op == "mul":
                    expected = [(x * y) & mask for x, y in zip(a, b)]
                elif op == "shl":
                    expected = [(x << (y % bits)) & mask for x, y in zip(a, b)]
                elif op == "shru":
                    expected = [x >> (y % bits) for x, y in zip(a, b)]
                elif op == "shrs":
                    sign = 1 << (bits - 1)
                    expected = [(((x ^ sign) - sign) >> (y % bits)) & mask for x, y in zip(a, b)]
                elif op == "shift_sum":
                    expected = []
                    for x, y in zip(a, b):
                        wrapped = (x + y) & mask
                        signed = wrapped if wrapped < (1 << (bits - 1)) else wrapped - (1 << bits)
                        expected.append(((signed >> (y % bits)) + (wrapped >> (x % bits))) & mask)
                elif op == "reverse":
                    expected = a[::-1]
                else:
                    expected = [a[(j*j + 1) % n] for j in range(n)]
                # All pointers are lane-aligned, deliberately offset from a vector boundary.
                p = TOP + 128 + bits // 8
                q = p + 48
                out = (p, q, p + bits // 8, p + 96)[i % 4]
                for suffix in variants:
                    cpu.mem_write(p, lanes.pack(*a))
                    cpu.mem_write(q, lanes.pack(*b))
                    before = cpu.mem_read(out - 8, 32)
                    prepare(cpu, arch, sp)
                    cpu.reg_write(dst, out)
                    cpu.reg_write(lhs, p)
                    cpu.reg_write(rhs, q)
                    cpu.emu_start(symbols[name + suffix], STOP, count=4096)
                    assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
                    assert cpu.reg_read(result) == out
                    before[8:24] = lanes.pack(*expected)
                    assert cpu.mem_read(out - 8, 32) == before, (arch, name, suffix, i)
                    count += 1
    more = {
        "x86_64": (x86.UC_X86_REG_RCX, x86.UC_X86_REG_R8, x86.UC_X86_REG_R9),
        "aarch64": (arm.UC_ARM64_REG_X3, arm.UC_ARM64_REG_X4, arm.UC_ARM64_REG_X5),
        "riscv64": (rv.UC_RISCV_REG_A3, rv.UC_RISCV_REG_A4, rv.UC_RISCV_REG_A5),
    }[arch]
    for _ in range(32):
        values = [[rng.getrandbits(32) for _ in range(4)] for _ in range(5)]
        expected = [0] * 4
        for i in range(5):
            for j in range(i + 1, 5):
                for lane in range(4):
                    expected[lane] ^= (values[i][lane] - values[j][lane]) & 0xffffffff
        for suffix in ("", "_scalar"):
            prepare(cpu, arch, sp)
            for i, reg in enumerate((lhs, rhs, *more)):
                addr = TOP + 128 + i * 16
                cpu.mem_write(addr, struct.pack("<4I", *values[i]))
                cpu.reg_write(reg, addr)
            cpu.reg_write(dst, addr)
            cpu.emu_start(symbols["differences" + suffix], STOP, count=4096)
            assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
            assert cpu.reg_read(result) == addr
            assert cpu.mem_read(addr, 16) == struct.pack("<4I", *expected)
            count += 1
    # Shared scalar IEEE oracle. Compare permutation bits exactly, including
    # signaling NaNs. Arithmetic results may choose a different NaN payload.
    if arch == "riscv64":
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
    for width in (32, 64):
        n = 128 // width
        lanes = struct.Struct(f"<{n}" + ("I" if width == 32 else "Q"))
        cases = list(fp.inputs(width, unary=True))
        cases.extend(cases[:(-len(cases)) % n])
        for op, name in enumerate(("fadd", "fsub", "fmul", "fdiv", "freverse")):
            symbol = name + str(width)
            if arch != "riscv64" and op < 4:
                opcode = name if arch == "aarch64" else name[1:] + ("ps" if width == 32 else "pd")
                body = cpu.mem_read(symbols[symbol], 64)
                ops = []
                for ins in decoder.disasm(body, symbols[symbol]):
                    ops.append(ins.mnemonic)
                    if ins.mnemonic == "ret":
                        break
                assert opcode in ops, (arch, symbol, ops)
            for i in range(0, len(cases), n):
                pairs = cases[i:i+n]
                a, b = zip(*pairs)
                if op == 4:
                    expected = list(reversed(a))
                else:
                    expected = [fp.bits(fp.OPS[op](fp.number(x, width), fp.number(y, width)), width)
                                for x, y in pairs]
                for suffix in ("", "_scalar"):
                    p = TOP + 128 + width // 8
                    cpu.mem_write(p, lanes.pack(*a))
                    cpu.mem_write(p + 32, lanes.pack(*b))
                    prepare(cpu, arch, sp)
                    cpu.reg_write(dst, p)
                    cpu.reg_write(lhs, p)
                    cpu.reg_write(rhs, p + 32)
                    cpu.emu_start(symbols[symbol + suffix], STOP, count=256)
                    assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
                    assert cpu.reg_read(result) == p
                    for got, want in zip(lanes.unpack(cpu.mem_read(p, 16)), expected):
                        if op < 4 and math.isnan(fp.number(want, width)):
                            assert math.isnan(fp.number(got, width)), (arch, symbol, suffix, pairs)
                        else:
                            assert got == want, (arch, symbol, suffix, pairs, hex(got), hex(want))
                    count += 1
    # Inline IR. Exercise a scalar tail, live scalar FP values and enough
    # pointer arguments to require stack inputs and spills.
    extra, fp_result = {
        "x86_64": ((), x86.UC_X86_REG_XMM0),
        "aarch64": ((arm.UC_ARM64_REG_X6, arm.UC_ARM64_REG_X7), arm.UC_ARM64_REG_Q0),
        "riscv64": ((rv.UC_RISCV_REG_A6, rv.UC_RISCV_REG_A7), rv.UC_RISCV_REG_F10),
    }[arch]
    gp = (dst, lhs, rhs, *more, *extra)

    def invoke(name, *args):
        prepare(cpu, arch, sp)
        for reg, value in zip(gp, args):
            cpu.reg_write(reg, value)
        for i, value in enumerate(args[len(gp):]):
            cpu.mem_write(TOP + 8*i, struct.pack("<Q", value))
        cpu.emu_start(symbols[name], STOP, count=8192)
        assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP, (arch, name)
        return cpu.reg_read(result)

    if arch != "riscv64":
        for name, xop, aop in (("array_add", "paddd", "add"), ("array_mix", "pxor", "eor"),
                               ("array_update", "mulpd", "fmul"), ("array_delta", "subpd", "fsub"),
                               ("double_product", "mulpd", "fmul"),
                               ("product_delta", "mulpd", "fmul"), ("dot_pairs", "mulpd", "fmul"),
                               ("mul_then_add", "paddq", "add"), ("mul_then_add_blocks", "paddq", "add")):
            ops = []
            for ins in decoder.disasm(cpu.mem_read(symbols[name], 256), symbols[name]):
                if arch == "x86_64" or ".4s" in ins.op_str or ".2d" in ins.op_str or ".16b" in ins.op_str:
                    ops.append(ins.mnemonic)
                assert ins.mnemonic not in ("call", "bl", "blr")
                if ins.mnemonic == "ret":
                    break
            assert (xop if arch == "x86_64" else aop) in ops, (arch, name, ops)

    # The second operation reads the product through the returned pointer.
    # If the result aliases the right input, both operands have changed.
    left, right = TOP + 128, TOP + 160
    pair = struct.Struct("<QQ")
    for name in ("mul_then_add", "mul_then_add_blocks"):
        for out in (left, right, TOP + 192):
            for _ in range(32):
                a, b = [rng.getrandbits(64) for _ in range(2)], [rng.getrandbits(64) for _ in range(2)]
                cpu.mem_write(left, pair.pack(*a))
                cpu.mem_write(right, pair.pack(*b))
                expected = [(x*y + (x*y if out == right else y)) & ((1 << 64)-1) for x, y in zip(a, b)]
                assert invoke(name, out, left, right) == out
                assert cpu.mem_read(out, 16) == pair.pack(*expected), (arch, name, out)
                count += 1

    # Place the second input directly before an unmapped page. Reading
    # a whole vector for a short tail would cross the page boundary.
    for n in range(34):
        left = TOP + 260
        right = TOP + 8192 - n * 4
        a = [rng.getrandbits(32) for _ in range(n)]
        b = [rng.getrandbits(32) for _ in range(n)]
        words = struct.Struct(f"<{n}I")
        expected = words.pack(*[(x + y) & 0xffffffff for x, y in zip(a, b)])
        for out in (left, TOP + 516):
            if n:
                cpu.mem_write(left, words.pack(*a))
                cpu.mem_write(right, words.pack(*b))
            cpu.mem_write(out + 4*n, b"tail")
            assert invoke("array_add", out, left, right, n) == out + 4*n
            assert cpu.mem_read(out, 4*n + 4) == expected + b"tail", (arch, n)
            count += 1
    # Use a scalar forward loop as oracle, including loop-carried
    # dependencies at each short distance and across vector groups.
    for name, fmt, size in (("array_add", "I", 4), ("array_delta", "d", 8)):
        assert invoke(name, 0, 0, 0, 0) == 0
        data = struct.Struct(f"<40{fmt}")
        base = TOP + 256
        for n in (1, 2, 3, 4, 5, 8, 13, 17):
            for gap in range(-5, 6):
                for left, right in ((6, 22), (22, 6), (6, 7)):
                    dst = 6 + gap
                    want = [rng.getrandbits(32) if size == 4 else rng.randrange(-128, 128) / 8
                            for _ in range(40)]
                    cpu.mem_write(base, data.pack(*want))
                    for i in range(n):
                        x, y = want[left+i], want[right+i]
                        want[dst+i] = (x+y) & 0xffffffff if size == 4 else x-y
                    result_ptr = invoke(name, base + dst*size, base + left*size,
                                        base + right*size, n)
                    assert result_ptr == base + (dst+n)*size, (arch, name, gap, n)
                    assert cpu.mem_read(base, data.size) == data.pack(*want), (
                        arch, name, gap, n, left, right)
                    count += 1
    # In-place uses one advancing pointer for both reading and writing.
    # Recompute the oracle in memory order for all short overlaps.
    for n in range(10):
        for gap in range(-4, 5):
            src = 5 + gap
            data = struct.Struct("<20d")
            want = [rng.randrange(-32, 32) / 64 for _ in range(20)]
            cpu.mem_write(base, data.pack(*want))
            for i in range(n):
                diff = want[5+i] - want[src+i]
                want[5+i] += diff * diff
            assert invoke("array_update", base+40, base+8*src, n) == base+40+8*n
            assert cpu.mem_read(base, data.size) == data.pack(*want), (arch, gap, n)
            count += 1
    # Each input can independently carry a dependence across iterations.
    for n in range(18):
        for gap in range(-5, 6):
            for role in range(3):
                inputs = [24, 42, 60]
                inputs[role] = 6 + gap
                data = struct.Struct("<80I")
                want = [rng.getrandbits(32) for _ in range(80)]
                cpu.mem_write(base, data.pack(*want))
                for i in range(n):
                    x, y, z = (want[p+i] for p in inputs)
                    want[6+i] = ((x+y) & 0xffffffff) ^ z
                ptrs = [base+4*p for p in inputs]
                assert invoke("array_mix", base+24, *ptrs, n) == base+24+4*n
                assert cpu.mem_read(base, data.size) == data.pack(*want), (arch, gap, n, role)
                count += 1
    p, q = TOP + 256, TOP + 288
    cpu.mem_write(p, struct.pack("<dd", 1.5, 6.0))
    cpu.mem_write(q, struct.pack("<dd", 4.0, -0.5))
    assert invoke("double_product", p, p, q) == p
    assert cpu.mem_read(p, 16) == struct.pack("<dd", 6.0, -3.0)
    invoke("product_delta", p, q)
    assert cpu.reg_read(fp_result) & MASK == fp.bits(18.0, 64)
    assert cpu.mem_read(p, 16) == struct.pack("<dd", 24.0, 1.5)
    count += 2
    for _ in range(32):
        addrs = [TOP + 256 + i*16 for i in range(10)]
        values = [[rng.getrandbits(32) for _ in range(4)] for _ in range(9)]
        for addr, row in zip(addrs, values):
            cpu.mem_write(addr, struct.pack("<4I", *row))
        assert invoke("sum_nine", *addrs) == addrs[-1]
        expected = [sum(column) & 0xffffffff for column in zip(*values)]
        assert cpu.mem_read(addrs[-1], 16) == struct.pack("<4I", *expected)
        count += 1
    for pairs in range(33):
        a = [rng.uniform(-1e8, 1e8) for _ in range(pairs * 2)]
        b = [rng.uniform(-1e8, 1e8) for _ in range(pairs * 2)]
        expected = 0.0
        for x, y in zip(a, b):
            expected += x * y
        p, q = TOP + 256, TOP + 1024
        if pairs:
            cpu.mem_write(p, struct.pack(f"<{2*pairs}d", *a))
            cpu.mem_write(q, struct.pack(f"<{2*pairs}d", *b))
        invoke("dot_pairs", p if pairs else 0, q if pairs else 0, pairs)
        assert cpu.reg_read(fp_result) & MASK == fp.bits(expected, 64), (arch, pairs, expected)
        count += 1
    # Two I128 arguments occupy four integer registers on each target.
    # Watch the entire local stack, excluding the x86 return address.
    second = x86.UC_X86_REG_RDX if arch == "x86_64" else lhs
    traffic = []

    def stack_access(uc, access, addr, size, value, data):
        traffic.append((addr, size))

    end = TOP - (9 if arch == "x86_64" else 1)
    hook = cpu.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, stack_access,
                        begin=TOP - 8192, end=end)
    for _ in range(64):
        lo, hi, a, b = [rng.getrandbits(64) for _ in range(4)]
        low = ((hi + b) * a - lo) & MASK
        high = ((lo + a) * b - hi) & MASK
        for name, pair in [("integer_mix", (low, high)), ("integer_logic", (lo ^ a, hi ^ b))]:
            got = invoke(name, lo, hi, a, b), cpu.reg_read(second)
            assert got == pair, (arch, name, got, pair)
            assert not traffic, (arch, name, traffic)
            count += 1
    cpu.hook_del(hook)
    print(arch, count, "vector executions passed")


if __name__ == "__main__":
    for target in ("x86_64", "aarch64", "riscv64"):
        check(target)
        check_limbs(target)
        check_vectors(target)
        # Scalar RV64 executes over 11k instructions across these groups.
        check_c_entry(target, "vector-value", "run_vector_maps")
        check_c_entry(target, "vector-value", "run_vector_lanes")
        check_traps(target)
        check_sites(target)
        check_c_entry(target, "void")
        check_c_entry(target, "data")
        check_c_entry(target, "floating")
        check_c_entry(target, "floating", "run_flag_words")
        # Keep independent instruction budgets for both groups of C callers.
        check_c_entry(target, "records", "run_float_records")
        check_c_entry(target, "records", "run_integer_records")
        check_records(target)
        check_flags(target)
        check_mixed_clobbers(target)
        check_rotation(target)
