"""Execute graphs whose branches land just inside and just outside each encoding."""
from collections import defaultdict
from itertools import product
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

MIB, BIT = 1 << 20, 1 << 15
BASE, STOP, TOP = 0x1000000, 0x4000000, 0x5000000
COMPARE, CHECKED = range(10), range(3)
SHAPES = ((0, COMPARE), (1, COMPARE), (2, range(2)), (3, range(1)), (4, range(1)),
          (5, CHECKED), (6, CHECKED), (7, range(2)))


class Target:
    def __init__(self, arch):
        self.arch = arch
        if arch == "x86_64":
            self.cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
            self.decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
            self.args = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI
            self.result, self.sp, self.pc = x86.UC_X86_REG_RAX, x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
            self.link = None
            # x86 distances start at the end of the instruction.
            self.limits = {(shape, kind, 2, end) for shape, kind, end in (
                (0, "jcc", 127), (1, "jmp", 127), (1, "jcc", 127), (2, "jcc", -128),
                (3, "jmp", -128), (4, "jcc", 127), (5, "jcc", 127), (6, "jmp", -128),
                (7, "jcc", 127))}
        elif arch == "aarch64":
            self.cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
            self.decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
            self.args = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1
            self.result, self.sp, self.pc = self.args[0], arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
            self.link = arm.UC_ARM64_REG_LR
            self.limits = {(shape, "jcc", 4, end) for shape, end in (
                (0, MIB - 4), (2, -MIB), (4, MIB - 4), (5, MIB - 4))}
            # A test of one bit reaches 32 KiB. Beyond it, one skips a jump.
            self.limits |= {(2, "bit", 4, -BIT), (7, "bit", 4, BIT - 4)}
        else:
            self.cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
            self.decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
            self.args = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1
            self.result, self.sp, self.pc = self.args[0], rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
            self.link = rv.UC_RISCV_REG_RA
            self.limits = {(shape, "jcc", 4, end) for shape, end in (
                (0, 4092), (2, -4096), (4, 4092), (5, 4092), (7, 4092))}
            # Conditions become JAL beyond 4 KiB, so every shape can reach its limit.
            self.limits |= {(shape, "jmp", 4, end) for shape, end in (
                (0, MIB - 4), (1, MIB - 4), (2, -MIB), (3, MIB - 4), (3, -MIB),
                (4, MIB - 4), (5, MIB - 4), (6, -MIB), (7, MIB - 4))}
        self.cpu.mem_map(BASE, 0x200000, u.UC_PROT_READ | u.UC_PROT_EXEC)
        self.cpu.mem_map(STOP, 4096, u.UC_PROT_READ | u.UC_PROT_EXEC)
        self.cpu.mem_map(TOP - 65536, 65536, u.UC_PROT_READ | u.UC_PROT_WRITE)
        self.decoder.detail = True

    def cases(self):
        """Padding sizes that carry every shape across each limit."""
        near, far = (), range(MIB - 64, MIB + 8, 4)
        if self.arch == "x86_64":
            near, far = range(56, 140), ()
        elif self.arch == "riscv64":
            near = range(4096 - 96, 4096 + 8, 4)
        else:
            yield from product((2, 7), range(2), (32, 64), range(BIT - 64, BIT + 8, 4))
        for shape, ops in SHAPES:
            yield from product([shape], ops, (32, 64), near)
            # A megabyte per graph. Sweep one operation, rotate the others.
            for i, gap in enumerate(far):
                yield shape, ops[-1], 64, gap
                yield shape, ops[i % len(ops)], 32, gap

    def padding(self, size):
        """The same hops over traps that the emitter writes."""
        out = b""
        while len(out) < size:
            hop = min(size - len(out), 64 if self.arch == "x86_64" else 65536)
            if self.arch == "x86_64":
                out += b"\x90" if hop == 1 else bytes([0xeb, hop - 2]) + b"\xcc" * (hop - 2)
            elif self.arch == "aarch64":
                out += struct.pack("<I", 0x14000000 | hop // 4) + b"\0\0\x20\xd4" * (hop // 4 - 1)
            else:
                jal = 0x6f | (hop & 0x7fe) << 20 | (hop & 0x800) << 9 | hop & 0xff000
                out += struct.pack("<I", jal) + b"\x73\0\x10\0" * (hop // 4 - 1)
        return out

    def load(self, code):
        self.cpu.mem_write(BASE, code)
        self.cpu.ctl_remove_cache(BASE, BASE + len(code))

    def run(self, a, b, bits, limit):
        sign = 1 << 63
        for reg, value in zip(self.args, (a, b)):
            if self.arch == "riscv64":
                self.cpu.reg_write(reg, value & ((1 << 64) - 1))
            elif bits == 32:
                # Only the low word of a narrow argument is defined.
                self.cpu.reg_write(reg, value & 0xffffffff | 0x5a5a5a5a00000000)
            else:
                self.cpu.reg_write(reg, value & ((1 << 64) - 1))
        top = TOP - 4096
        if self.link is None:
            top -= 8
            self.cpu.mem_write(top, struct.pack("<Q", STOP))
        else:
            self.cpu.reg_write(self.link, STOP)
        self.cpu.reg_write(self.sp, top)
        self.cpu.emu_start(BASE, STOP, count=limit)
        assert self.cpu.reg_read(self.pc) == STOP, "did not return"
        assert self.cpu.reg_read(self.sp) == TOP - 4096, "stack pointer"
        value = self.cpu.reg_read(self.result)
        if self.arch == "riscv64":
            assert bits == 64 or (value + sign) % (1 << 64) - sign == signed(value, 32), "extension"
        return signed(value, bits)

    def branches(self, code, gap):
        """Yield (class, encoded bytes, displacement) outside the padding."""
        pad = self.padding(gap)
        start = code.find(pad)
        assert start >= 0, "padding"
        end = start + gap
        for at, part in ((0, code[:start]), (end, code[end:])):
            size = 0
            for ins in self.decoder.disasm(part, at):
                size += ins.size
                relative = cs.CS_GRP_BRANCH_RELATIVE in ins.groups
                if not relative and self.arch != "riscv64":
                    continue
                name = ins.mnemonic
                if name in ("ret", "jalr", "jr"):
                    continue
                if self.arch == "riscv64":
                    if not name.startswith("b") and name not in ("j", "jal"):
                        continue
                    displacement = ins.operands[-1].imm
                else:
                    origin = ins.address + (ins.size if self.arch == "x86_64" else 0)
                    displacement = ins.operands[-1].imm - origin
                kind = "jmp" if name in ("j", "jal", "jmp", "b") else "bit" if name.startswith("tb") else "jcc"
                yield kind, ins.size, displacement
            assert size == len(part), "undecoded instruction"


def signed(value, bits):
    sign = 1 << (bits - 1)
    return ((value & ((1 << bits) - 1)) ^ sign) - sign


def unsigned(value, bits):
    return value & ((1 << bits) - 1)


def compare(op, a, b, bits):
    x, y = unsigned(a, bits), unsigned(b, bits)
    return (a == b, a != b, a < b, x < y, a <= b, x <= y, a > b, x > y, a >= b, x >= y)[op]


def reference(shape, op, bits, a, b):
    if shape == 0:
        return a - b if compare(op, a, b, bits) else a + b
    if shape == 1:
        if compare(op, a, b, bits):
            return b - a
        return a - b if unsigned(a, bits) < 5 else -a
    if shape in (2, 3):
        n = b & 3
        return a * (n if shape == 3 else max(n, 1) if op == 0 else n + 1)
    if shape == 4:
        return a - b if a < b else 11 if a == b else a + b
    if shape == 7:
        return a - b if (a < 0) == (op == 0) else a + b
    step = (lambda x: x + b, lambda x: x - b, lambda x: x * b)[op]
    if shape == 5:
        value = step(a)
        return value if signed(value, bits) == value else 77
    while signed(step(a), bits) == step(a):
        a = step(a)
    return a


def inputs(shape, op, bits):
    top = (1 << (bits - 1)) - 1
    if shape == 6:
        # Overflow after a few rounds, in both directions.
        step = (1 << 9) + 1 if op == 2 else 1 << (bits - 3)
        return [(1, step), (-1, -step), (7, step)]
    if shape in (2, 3):
        return [(5, 0), (-3, 1), (top, 3)]
    return [(1, 2), (2, 1), (3, 3), (-1, 1), (1, -1), (top, 1), (-top - 1, -1), (-top - 1, top),
            (9, 9), (9, -9)]


def check(arch):
    target = Target(arch)
    cases = list(target.cases())
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "requests"
        path.write_bytes(b"".join(struct.pack("<3BI", *case) for case in cases))
        reply = subprocess.Popen(["target/branch-limits", arch, path], stdout=subprocess.PIPE)
        seen, accepted, rejected, runs = defaultdict(set), defaultdict(set), defaultdict(set), 0
        for case in cases:
            status, size = struct.unpack("<BI", reply.stdout.read(5))
            shape, op, bits, gap = case
            if status:
                rejected[shape, op, bits].add(gap)
                continue
            accepted[shape, op, bits].add(gap)
            code = reply.stdout.read(size)
            assert len(code) == size
            for kind, width, displacement in target.branches(code, gap):
                seen[shape, kind, width].add(displacement)
            target.load(code)
            for a, b in inputs(shape, op, bits):
                want = signed(reference(shape, op, bits, a, b), bits)
                try:
                    actual = target.run(a, b, bits, 10000)
                except (u.UcError, AssertionError) as error:
                    raise SystemExit(f"{arch} {case} ({a}, {b}): {error}") from error
                assert actual == want, (arch, case, a, b, actual, want)
                runs += 1
        assert not reply.stdout.read(1) and reply.wait() == 0
    # Every limit was reached exactly, and nothing was encoded beyond it.
    for shape, kind, width, limit in target.limits:
        values = seen[shape, kind, width]
        assert (max(values) if limit > 0 else min(values)) == limit, (arch, shape, kind, limit)
    for case, gaps in rejected.items():
        assert arch == "riscv64" and not any(gap > min(gaps) for gap in accepted[case]), (arch, case)
        assert min(gaps) > MIB - 64, (arch, case)
    assert (arch == "riscv64") == bool(rejected)
    print(arch, len(cases), "graphs,", runs, "boundary executions passed")


for name in sys.argv[1:] or ("x86_64", "aarch64", "riscv64"):
    check(name)
