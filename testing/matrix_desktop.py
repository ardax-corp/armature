"""Function bodies and unwind data of the Windows and macOS test objects.

Each Body gets a `frame`. Its `caller` method recovers the caller's stack
pointer, return address and preserved registers from the registers and memory
of a stopped emulator, as the system's unwinder does.
"""
import struct

from unicorn import arm64_const as arm, x86_const as x86

from elf_functions import Body

GENERAL = [getattr(x86, "UC_X86_REG_" + r) for r in
           "RAX RCX RDX RBX RSP RBP RSI RDI R8 R9 R10 R11 R12 R13 R14 R15".split()]
RSP, RBP = GENERAL[4:6]


def word(cpu, address):
    return int.from_bytes(cpu.mem_read(address, 8), "little")


def cut(data, start, size, offset):
    body = Body(data[start:start + size])
    body.start = offset
    return body


class WindowsFrame:
    """UNWIND_INFO version 1, without chained entries or machine frames."""

    def __init__(self, data, at):
        head, self.prologue, count, frame = data[at:at + 4]
        if head & 7 != 1 or head >> 3 & 4:
            raise ValueError(f"unwind information {head:#x}")
        self.pointer, self.distance = frame & 15, (frame >> 4) * 16
        slots = struct.unpack_from(f"<{count}H", data, at + 4)
        self.codes, i = [], 0
        while i < count:
            offset, op, info = slots[i] & 255, slots[i] >> 8 & 15, slots[i] >> 12
            size = {1: 2 + info, 4: 2, 5: 3, 8: 2, 9: 3}.get(op, 1)
            if op not in (0, 1, 2, 3, 4, 5, 8, 9):
                raise ValueError(f"unwind code {op}")
            rest = slots[i + 1:i + size]
            value = rest[0] if len(rest) == 1 else sum(x << 16 * n for n, x in enumerate(rest))
            self.codes.append((offset, op, info, value))
            i += size

    def damaged(self):
        """Lose the saved frame pointer, or the frame pointer itself."""
        codes = self.codes
        for kept in ([c for c in codes if c[1] != 0], [c for c in codes if c[1] != 3]):
            self.codes = kept
            yield
        self.codes = codes

    def leave(self, code, at):
        """The stack adjustment and pops between `at` and a return, or None.

        The system recognizes an epilogue by these instructions alone.
        """
        steps = []
        if code[at:at + 3] in (b"\x48\x83\xc4", b"\x48\x81\xc4"):  # add rsp
            size = 1 if code[at + 1] == 0x83 else 4
            steps.append((RSP, RSP, int.from_bytes(code[at + 3:at + 3 + size], "little", signed=True)))
            at += 3 + size
        elif self.pointer and code[at] == 0x48 | self.pointer >> 3 and code[at + 1:at + 2] == b"\x8d" \
                and code[at + 2] & 0x3f == 0x20 | self.pointer & 7 and code[at + 2] >> 6 in (1, 2):  # lea rsp
            size = 1 if code[at + 2] >> 6 == 1 else 4
            steps.append((RSP, GENERAL[self.pointer],
                          int.from_bytes(code[at + 3:at + 3 + size], "little", signed=True)))
            at += 3 + size
        while True:
            high = code[at:at + 1] == b"\x41"
            byte = code[at + high] if at + high < len(code) else 0
            if byte >> 3 != 11:
                break
            steps.append((GENERAL[byte & 7 | high << 3], None, 0))
            at += 1 + high
        last = code[at:at + 3]
        if last[:1] == b"\xc3" or last[:2] == b"\xf3\xc3":
            return steps
        # A tail call through a register needs the REX.W prefix.
        tail = len(last) == 3 and last[0] & 0xfe == 0x48 and last[1] == 0xff and last[2] & 0xf8 == 0xe0
        return steps if tail else None

    def caller(self, cpu, code, at):
        regs = {}

        def get(reg):
            return regs[reg] if reg in regs else cpu.reg_read(reg)

        def pop(reg):
            sp = get(RSP)
            regs[reg] = word(cpu, sp)
            if reg != RSP:
                regs[RSP] = sp + 8

        steps = self.leave(code, at) if at >= self.prologue else None
        if steps is not None:
            for reg, source, size in steps:
                if source is None:
                    pop(reg)
                else:
                    regs[reg] = get(source) + size
        else:
            done = [c for c in self.codes if at >= c[0]]
            base = get(RSP)
            if any(op == 3 for _, op, _, _ in done):
                base = get(GENERAL[self.pointer]) - self.distance
            for _, op, info, value in done:
                if op == 0:
                    pop(GENERAL[info])
                elif op in (1, 2):
                    regs[RSP] = get(RSP) + (8 * info + 8 if op == 2 else value if info else 8 * value)
                elif op == 3:
                    regs[RSP] = base
                elif op in (4, 5):
                    regs[GENERAL[info]] = word(cpu, base + (8 * value if op == 4 else value))
                else:
                    address = base + (16 * value if op == 8 else value)
                    regs[x86.UC_X86_REG_XMM0 + info] = int.from_bytes(cpu.mem_read(address, 16), "little")
        sp = regs.pop(RSP, None) or cpu.reg_read(RSP)
        return sp + 8, word(cpu, sp), regs


class CompactFrame:
    """A macOS compact unwind encoding for a function with a frame record.

    It describes the body only. While the record is being made, and at the
    final return or tail call, the system has no answer and neither has this class.
    """

    def __init__(self, encoding, arm64, code):
        self.encoding, self.arm = encoding, arm64
        made = b"\xfd\x7b\xbf\xa9\xfd\x03\x00\x91" if arm64 else b"\x55\x48\x89\xe5"
        if encoding & 0x0f000000 != (0x04000000 if arm64 else 0x01000000) or encoding >> 28:
            raise ValueError(f"compact unwind encoding {encoding:#x}")
        if not code.startswith(made):
            raise ValueError("no frame record at the start of the function")
        self.ready = len(made)

    def damaged(self):
        """Lose the saved registers, or claim one that nothing saved."""
        encoding = self.encoding
        mode = encoding & 0xff000000
        self.encoding = mode if encoding != mode else mode | (1 if self.arm else 1 << 16 | 1)
        yield
        self.encoding = encoding

    def saved(self):
        """Register and byte offset from the frame record of each saved register."""
        code = self.encoding
        if not self.arm:
            order = (None, *(getattr(x86, "UC_X86_REG_" + r) for r in ("RBX", "R12", "R13", "R14", "R15")))
            return [(order[code >> 3 * i & 7], 8 * i - 8 * (code >> 16 & 255))
                    for i in range(5) if code >> 3 * i & 7]
        pairs = [(f"X{r}", f"X{r + 1}") for r in range(19, 29, 2) if code >> (r - 19) // 2 & 1]
        pairs += [(f"D{r}", f"D{r + 1}") for r in range(8, 16, 2) if code >> 8 + (r - 8) // 2 & 1]
        return [(getattr(arm, "UC_ARM64_REG_" + name), -8 - 8 * i)
                for i, name in enumerate(name for pair in pairs for name in pair)]

    def settled(self, code, at):
        """Whether an unwinder can stop here: at a call, or at a trap.

        The saves follow the frame record, and returns reload them, so the
        record does not hold at every other instruction.
        """
        if self.arm:
            word = int.from_bytes(code[at:at + 4], "little")
            return word >> 26 == 0x25 or word & 0xfffffc1f == 0xd63f0000 or word >> 21 == 0x6a1
        at += code[at] == 0x41
        return code[at] == 0xe8 or code[at] == 0xff and code[at + 1] >> 3 & 7 == 2 or code[at:at + 2] == b"\x0f\x0b"

    def leaves(self, code, at):
        """Whether a return or a jump through a register starts here."""
        if self.arm:
            return int.from_bytes(code[at:at + 4], "little") & 0xfffffc1f in (0xd61f0000, 0xd65f0000)
        jump = code[at + (code[at] & 0xf0 == 0x40):][:2]
        return jump[:1] == b"\xc3" or jump[:1] == b"\xff" and jump[1] & 0xf8 == 0xe0

    def caller(self, cpu, code, at):
        if at < self.ready or self.leaves(code, at):
            return None
        pointer = arm.UC_ARM64_REG_X29 if self.arm else RBP
        frame = cpu.reg_read(pointer)
        regs = {reg: word(cpu, frame + offset) for reg, offset in self.saved()}
        regs[pointer] = word(cpu, frame)
        return frame + 16, word(cpu, frame + 8), regs


def windows(path):
    """Bodies of a COFF object. Every function needs an entry in .pdata."""
    data = path.read_bytes()
    machine, sections, _, symbols, count = struct.unpack_from("<HHIII", data)
    assert machine == 0x8664
    strings, start, names = symbols + 18 * count, {}, {}
    for i in range(sections):
        name, _, _, size, at, fixes, _, total, _, _ = struct.unpack_from("<8s6I2HI", data, 20 + 40 * i)
        start[name.rstrip(b"\0")] = at, size, fixes, total, i + 1
    text, _, _, _, number = start[b".text"]
    for i in range(count):
        zero, offset, value, section, kind, _, _ = struct.unpack_from("<IIIhHBB", data, symbols + 18 * i)
        if section == number and kind == 0x20:
            name = data[strings + offset:].split(b"\0", 1)[0] if zero == 0 else \
                data[symbols + 18 * i:symbols + 18 * i + 8].rstrip(b"\0")
            names[value] = name.decode()
    pdata, size, fixes, total, _ = start[b".pdata"]
    if total == 0xffff:  # The first record holds the count.
        total = struct.unpack_from("<I", data, fixes)[0] - 1
        fixes += 10
    base = {}
    for site, symbol, _ in struct.iter_unpack("<IIH", data[fixes:fixes + 10 * total]):
        base[site] = struct.unpack_from("<I", data, symbols + 18 * symbol + 8)[0]
    bodies = {}
    for at in range(0, size, 12):
        begin, end, info = (struct.unpack_from("<I", data, pdata + at + k)[0] + base[at + k] for k in (0, 4, 8))
        body = bodies[names.pop(begin)] = cut(data, text + begin, end - begin, begin)
        body.frame = WindowsFrame(data, start[b".xdata"][0] + info)
    assert not names, f"no unwind entry for {names}"
    return bodies


def macos(path):
    """Bodies of a Mach-O object. Every function needs a compact unwind entry."""
    data = path.read_bytes()
    cpu, commands = struct.unpack_from("<I8xI", data, 4)
    at, sections, names = 32, {}, {}
    for _ in range(commands):
        kind, size = struct.unpack_from("<II", data, at)
        if kind == 0x19:
            for i in range(struct.unpack_from("<I", data, at + 64)[0]):
                name, _, address, length, offset = struct.unpack_from("<16s16sQQI", data, at + 72 + 80 * i)
                sections[name.rstrip(b"\0")] = address, length, offset
        elif kind == 2:
            table, count, strings = struct.unpack_from("<III", data, at + 8)
            for i in range(count):
                name, flags, _, _, value = struct.unpack_from("<IBBHQ", data, table + 16 * i)
                if flags & 0x0e == 0x0e:
                    names[value] = data[strings + name:].split(b"\0", 1)[0].decode().removeprefix("_")
        at += size
    address, _, text = sections[b"__text"]
    _, length, entries = sections[b"__compact_unwind"]
    bodies = {}
    for at in range(entries, entries + length, 32):
        begin, size, encoding = struct.unpack_from("<QII", data, at)
        body = bodies[names.pop(begin)] = cut(data, text + begin - address, size, begin)
        body.frame = CompactFrame(encoding, cpu == 0x100000c, body)
    assert not names, f"no unwind entry for {names}"
    return bodies
