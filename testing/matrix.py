"""Compare random typed graphs on native and WebAssembly targets with the matrix_cases interpreter."""
import argparse
from bisect import bisect_right
import copy
from itertools import chain, islice
import os
from pathlib import Path
import random
import re
import struct
import subprocess
import tempfile

import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

from elf_functions import functions
import matrix_cases as m
import matrix_wasm
import matrix_desktop as desktop
import rv64_isa
import rv64_optional as optional
from matrix_cases import (BITS, BOOL, BUFFERS, CALLBACK, DATA, F32, F64, FLOATS, I32, I64, I128,
                          RESULT, SHARED, SIZE, VOID,
                          edges_of, encode, generate, has_nan, inputs, interpret, joined, map_exit,
                          operand_ids, parted, reply,
                          reply_value, types_of)

TOP, BASE, STOP = 0x80000, 0x100000, 0x200000
# The object reader of each target, or its ELF machine number.
MACHINES = {"x86_64": 62, "aarch64": 183, "riscv64": 243, "x86_64-windows": desktop.windows,
            "x86_64-macos": desktop.macos, "aarch64-macos": desktop.macos}
WASM = "wasm32"
FIELD, VECTOR, COPY = "field", "vector", "copy"
REJECTED = re.compile(r"(optimize|emit) Error::Unsupported")
VARIANTS = ("as written", "scalar passes", "Fast", "Full", "FullPageReads")


class Machine:
    """Registers and argument rules, written from the six platform ABIs."""

    def __init__(self, target):
        self.target = target
        self.name, *self.features = target.split("+")
        arch, _, system = self.name.partition("-")
        self.arch, self.windows, self.apple = arch, system == "windows", system == "macos"
        # Apple Arm64 packs stack arguments by their size.
        self.packs = self.apple and arch == "aarch64"
        # Types that the compiler rejects in signatures of this target.
        self.banned = {I128} if self.windows else set()
        # Bytes below the stack pointer that no signal handler overwrites.
        self.red_zone = 128 if arch == "x86_64" and not self.windows or self.packs else 0
        if arch == "x86_64":
            self.setup = u.UC_ARCH_X86, u.UC_MODE_64
            names = "RDI RSI RDX RCX R8 R9".split()
            self.ints = [getattr(x86, "UC_X86_REG_" + r) for r in names]
            self.floats = [x86.UC_X86_REG_XMM0 + i for i in range(8)]
            self.results = [x86.UC_X86_REG_RAX, x86.UC_X86_REG_RDX]
            self.saved = [getattr(x86, "UC_X86_REG_" + r) for r in "RBX RBP R12 R13 R14 R15".split()]
            self.saved_floats = []
            self.volatile = [*self.ints, x86.UC_X86_REG_RAX, x86.UC_X86_REG_R10, x86.UC_X86_REG_R11]
            self.volatile_floats = [x86.UC_X86_REG_XMM0 + i for i in range(16)]
            self.wide = self.floats
            self.sp, self.pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
            self.ret, self.pushed = b"\xc3", 8
            if self.windows:
                self.ints, self.floats, self.results = [self.ints[i] for i in (3, 2, 4, 5)], self.floats[:4], self.results[:1]
                self.saved += [x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI]
                self.saved_floats = self.volatile_floats[6:]
                self.volatile = [r for r in self.volatile if r not in self.saved]
                self.volatile_floats = self.volatile_floats[:6]
        elif arch == "aarch64":
            self.setup = u.UC_ARCH_ARM64, u.UC_MODE_ARM
            regs = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(31)]
            vectors = [getattr(arm, f"UC_ARM64_REG_D{i}") for i in range(32)]
            self.ints, self.floats, self.results = regs[:8], vectors[:8], regs[:2]
            self.saved, self.saved_floats = regs[19:30], vectors[8:16]
            self.volatile = regs[:18]
            if self.apple:  # X18 belongs to the system.
                self.saved = regs[18:30]
            # A callee keeps only the low half of V8 to V15.
            self.volatile_floats = [getattr(arm, f"UC_ARM64_REG_Q{i}") for i in range(32)]
            self.wide = self.volatile_floats[:8]
            self.sp, self.pc = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
            self.ret, self.pushed = struct.pack("<I", 0xd65f03c0), 0
        else:
            self.setup = u.UC_ARCH_RISCV, u.UC_MODE_RISCV64
            regs = [rv.UC_RISCV_REG_X0 + i for i in range(32)]
            vectors = [rv.UC_RISCV_REG_F0 + i for i in range(32)]
            self.ints, self.floats, self.results = regs[10:18], vectors[10:18], regs[10:12]
            self.saved = [regs[8], regs[9], *regs[18:28]]
            self.saved_floats = [vectors[8], vectors[9], *vectors[18:28]]
            self.volatile = [*regs[5:8], *regs[10:18], *regs[28:32]]
            self.volatile_floats = [v for v in vectors if v not in self.saved_floats]
            self.sp, self.pc = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
            self.ret, self.pushed = struct.pack("<I", 0x8067), 0

    def dwarf(self, name):
        """The register that llvm-dwarfdump prints under this name."""
        if self.arch == "x86_64":
            return getattr(x86, "UC_X86_REG_" + name)
        number = int(re.search(r"\d+", name)[0]) if name != "WSP" else 31
        if self.arch == "aarch64":
            kind = "X" if name[0] in "WX" else "D"
            return self.sp if name == "WSP" else getattr(arm, f"UC_ARM64_REG_{kind}{number}")
        return (rv.UC_RISCV_REG_X0 if name[0] == "X" else rv.UC_RISCV_REG_F0) + number

    def rounding(self, mode):
        """Control register and value. Each ABI lets the caller choose the mode."""
        if self.arch == "x86_64":
            self.rounding_mask = 3 << 13
            return x86.UC_X86_REG_MXCSR, 0x1f80 | {"nearest": 0, "down": 1, "up": 2, "zero": 3}[mode] << 13
        if self.arch == "aarch64":
            self.rounding_mask = 3 << 22
            return arm.UC_ARM64_REG_FPCR, {"nearest": 0, "up": 1, "down": 2, "zero": 3}[mode] << 22
        self.rounding_mask = 7
        return rv.UC_RISCV_REG_FRM, {"nearest": 0, "zero": 1, "down": 2, "up": 3}[mode]

    def places(self, types, named=-1, result=False):
        """Pieces of each argument and the size of the stack area.

        A piece is a location, the type it holds there and its first bit. Packed
        struct words are I64. FIELD is an I32 whose upper half the ABI ignores.
        VECTOR fills one 16-byte register. COPY is the address of a private copy.
        """
        if self.windows:
            return self.positions(types, named, result)
        ints = self.results if result else self.ints
        floats = self.floats[:2] if result else self.floats
        used, taken, stack, out = 0, 0, 0, []
        riscv, arm64 = self.arch == "riscv64", self.arch == "aarch64"

        def memory(words, kind):
            nonlocal stack
            start = (stack + align - 1) & -align
            stack = start + (SIZE[t] if align < 8 else 8 * words)
            return [(("stack", start + 8 * k), kind, 64 * k) for k in range(words)]

        def integers(words, kind, pair=False):
            """Integer registers, or the stack once they cannot hold every word."""
            nonlocal used, stack
            if arm64 and pair and not self.packs:
                used += used & 1
            free = len(ints) - used
            if free < words:
                if riscv and free:  # Only LP64D splits a value.
                    used += 1
                    return [(ints[-1], kind, 0), *((p, kind, 64) for p, _, _ in memory(1, kind))]
                if arm64:
                    used = len(ints)
                return memory(words, kind)
            used += words
            return [(ints[used - words + k], kind, 64 * k) for k in range(words)]

        def fieldwise(kinds, at):
            """One register of the right file per field."""
            nonlocal used, taken
            pieces = []
            for kind, sse, bit in zip(kinds, in_floats, at):
                pieces.append((floats[taken] if sse else ints[used], kind, bit))
                taken, used = taken + sse, used + (not sse)
            return pieces

        for i, t in enumerate(types):
            # LP64D passes unnamed floats like integers.
            free = 0 if riscv and 0 <= named <= i else len(floats) - taken
            words = (BITS[t] + 63) // 64
            align = 16 if t == I128 or t in m.VECTORS else 8
            if self.packs and 0 <= named <= i:
                out.append(memory(1, t))
                continue
            if self.packs and (t not in m.FIELDS or t == 7):
                align = max(align, 16) if t == I128 else SIZE[m.FIELDS[t][0] if t in m.FIELDS else t]
            if t in m.VECTORS and not riscv:
                if free:
                    out.append([(self.wide[taken], VECTOR, 0)])
                    taken += 1
                else:
                    out.append(memory(2, I64))
                continue
            if t not in m.FIELDS or t in m.VECTORS:
                # LP64D passes a vector like a 128-bit integer.
                wide = t == I128 or t in m.VECTORS
                if t not in FLOATS:
                    out.append(integers(words, I64 if wide else t, wide))
                elif free:
                    out.append([(floats[taken], t, 0)])
                    taken += 1
                else:
                    out.append(integers(1, t) if riscv else memory(1, t))
                continue
            kinds = m.FIELDS[t]
            in_floats = [f in FLOATS for f in kinds]
            at = 0, BITS[kinds[0]]
            if arm64 and not all(in_floats):
                out.append(integers(words, I64))
                continue
            if riscv:
                kinds = [FIELD if f == I32 else f for f in kinds]
            elif not arm64:
                # Each eightbyte has one class. An integer field makes it INTEGER.
                in_floats = [all(in_floats)] if words == 1 else in_floats
                kinds, at = [I64] * words, range(0, 64 * words, 64)
            if sum(in_floats) <= free and len(kinds) - sum(in_floats) <= len(ints) - used:
                out.append(fieldwise(kinds, at))
            elif riscv:
                out.append(integers(words, I64))
            else:
                # AAPCS64 stops using vector registers once a struct misses them.
                taken = len(floats) if arm64 else taken
                out.append(memory(words, I64))
        self.vectors = taken
        return out, stack

    def positions(self, types, named, result):
        """Windows x64: one register or stack word for each argument, chosen by its index."""
        out = []
        if result and types[0] in m.VECTORS:
            return [[(self.wide[0], VECTOR, 0)]], 0
        for i, t in enumerate(types):
            whole = t not in m.LARGE and t not in m.VECTORS
            # An unnamed float is in both registers. Callees read the integer one.
            bank = self.floats if t in FLOATS and not 0 <= named <= i else self.results if result else self.ints
            place = bank[i] if i < 4 else ("stack", 8 * i)
            out.append([(place, COPY if not whole else I64 if t in m.SMALL else t, 0)])
        # The caller leaves room for the four registers.
        return out, 8 * max(4, len(types))

    def stacked(self, kind):
        """Bytes of a stack slot that hold a value of this kind."""
        return SIZE[kind] if self.packs else 8

    def returned(self, t):
        """Where a result travels that needs no address."""
        return self.fields(t) if t in BUFFERS else self.places([t], result=True)[0][0]

    def addressed(self, t):
        """Whether the caller supplies the address of a result, explicitly or not."""
        return t in BUFFERS or self.windows and t in m.LARGE

    def signature(self, types, result, named=-1):
        """Place a large result's address, then the other arguments."""
        if not self.addressed(result):
            return None, *self.places(types, named)
        if self.arch == "aarch64":
            where = None if self.fields(result) else arm.UC_ARM64_REG_X8
            return where, *self.places(types, named)
        (first, *rest), size = self.places([I64, *types], named)
        return first[0][0], rest, size

    def fields(self, t):
        """Registers of a struct of three or four doubles, which AArch64 returns whole."""
        kinds = m.FIELDS[t]
        if self.arch == "aarch64" and set(kinds) == {F64}:
            return [(self.floats[i], F64, 64 * i) for i in range(len(kinds))]
        return None

    def extended(self, t, place, value, rng):
        """Fill unused high bits with what the ABI guarantees, or with noise."""
        if t == BOOL and self.packs:
            return value | rng.getrandbits(32) << 32
        if t == FIELD:
            return value | rng.getrandbits(32) << 32
        if t in (VECTOR, COPY):
            return value
        if t == I32:
            if self.arch == "riscv64":
                return m.unsigned(m.signed(value, 32), 64)
            return value | rng.getrandbits(32) << 32
        if t == BOOL:
            return value if self.arch == "riscv64" else value | rng.getrandbits(56) << 8
        if t == F32:
            return value | (0xffffffff if self.boxed(t, place) else rng.getrandbits(32)) << 32
        return value

    def boxed(self, t, place):
        """RV64 treats an F32 as NaN unless its floating register has ones above it."""
        return self.arch == "riscv64" and t == F32 and place in self.floats

    def narrowed(self, t, place, word):
        """Read a value produced by compiled code, checking its extension."""
        if t == FIELD:
            return word & 0xffffffff
        if t in (VECTOR, COPY):
            return word
        if t == I32 and self.arch == "riscv64" and word != m.unsigned(m.signed(word & 0xffffffff, 32), 64):
            raise ValueError("I32 is not sign extended")
        if self.boxed(t, place) and word >> 32 != 0xffffffff:
            raise ValueError("F32 is not NaN-boxed")
        if t == BOOL:
            # Callers may declare an existing 32-bit integer type.
            value = word if self.arch == "riscv64" else word & 0xffffffff
            if value > 1:
                raise ValueError(f"Bool is {value:#x}")
            return value
        return word & ((1 << BITS[t]) - 1)


def singles(code):
    """Registers that RV64 single-precision instructions read and write, by offset."""
    found = {}
    for at in range(0, len(code) - 3, 4):
        word = int.from_bytes(code[at:at + 4], "little")
        opcode, rd, rs1, rs2 = word & 127, word >> 7 & 31, word >> 15 & 31, word >> 20 & 31
        function, kind = word >> 27, word >> 12 & 7
        single = word >> 25 & 3 == 0
        if opcode == 0x07 and kind == 2:  # FLW
            found[at] = (), rd
        elif opcode in (0x43, 0x47, 0x4b, 0x4f) and single:  # fused
            found[at] = (rs1, rs2, word >> 27), rd
        elif opcode != 0x53:
            continue
        elif function == 0x08:  # FCVT between formats, named by rs2 and fmt
            found[at] = (rs1,) if rs2 == 0 else (), rd if single else None
        elif not single:
            continue
        elif function in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05):  # arithmetic, sign, min and max
            found[at] = (rs1, rs2), rd
        elif function == 0x0b:  # FSQRT
            found[at] = (rs1,), rd
        elif function == 0x14:  # comparisons
            found[at] = (rs1, rs2), None
        elif function == 0x18 or function == 0x1c and kind == 1:  # to integer, FCLASS
            found[at] = (rs1,), None
        elif function in (0x1a, 0x1e):  # from integer, FMV.W.X
            found[at] = (), rd
    return found


def box_singles(cpu, code, failures):
    """Apply the NaN-boxing rules of the ISA, which Unicorn 2.1.4 leaves out.

    It clears the upper half of a single-precision result and ignores the
    upper half of an operand. Hardware fills it and reads a NaN instead.
    """
    table, written = singles(code), []

    def step(uc, address, length, data):
        if written:
            reg = written.pop()
            uc.reg_write(reg, uc.reg_read(reg) | 0xffffffff << 32)
        sources, result = table.get(address - BASE, ((), None))
        for i in sources:
            if uc.reg_read(rv.UC_RISCV_REG_F0 + i) >> 32 != 0xffffffff:
                failures.append(f"F32 operand f{i} is not NaN-boxed at {address - BASE:#x}")
                uc.emu_stop()
        if result is not None:
            written.append(rv.UC_RISCV_REG_F0 + result)

    if table:
        cpu.hook_add(u.UC_HOOK_CODE, step, begin=BASE, end=BASE + len(code) - 1)


def frame_rows(machine, path, bodies):
    """The unwind rows of each function: address, CFA and saved registers."""
    tool = os.getenv("LLVM_DWARFDUMP", "llvm-dwarfdump")
    text = subprocess.check_output([tool, "--eh-frame", path], text=True)
    found = {}
    for entry in re.split(r"\n(?=[0-9a-f]{8} )", text):
        bounds = re.search(r"FDE cie=.* pc=([0-9a-f]+)\.\.\.", entry)
        if not bounds:
            continue
        start, rows = int(bounds[1], 16), []
        for pc, base, offset, rules in re.findall(r"^  (0x[0-9a-f]+): CFA=(\w+?)([+-]\d+)?: (.*)$", entry, re.M):
            places = {}
            for name, rule in (r.split("=", 1) for r in rules.split(", ")):
                at = re.fullmatch(r"\[CFA([+-]\d+)\]", rule)
                if not at and rule != "same":
                    raise ValueError(f"unwind rule {name}={rule}")
                if at and name != "RIP":
                    places[machine.dwarf(name)] = int(at[1])
            rows.append((int(pc, 16) - start, machine.dwarf(base), int(offset or 0), places))
        found[start] = rows
    for body in bodies.values():
        body.rows = found[body.start]


def frame_step(code, top, saved):
    """Recover the caller's registers as Windows or macOS does."""
    others = {}  # By the restored registers, those that must still hold their value.

    def right(uc, pc):
        found = code.frame.caller(uc, code, pc)
        if not found:
            return True
        sp, back, regs = found
        settled = getattr(code.frame, "settled", None)
        if settled and not settled(code, pc):
            regs = {reg: value for reg, value in regs.items() if value == saved.get(reg)}
        if (sp, back) != (top, STOP) or any(saved.get(reg, value) != value for reg, value in regs.items()):
            return False
        key = tuple(regs)
        if key not in others:
            kept = [reg for reg in saved if reg not in regs]
            others[key] = kept, [saved[reg] for reg in kept]
        kept, values = others[key]
        return [*uc.reg_read_batch(kept)] == values
    return right


def row_step(code, top, saved):
    """Recover the caller's registers from the row of .eh_frame for an instruction."""
    starts, rows = [row[0] for row in code.rows], []
    for _, base, offset, places in code.rows:
        kept = [reg for reg in saved if reg not in places]
        stored = sorted((at, saved[reg].to_bytes(8, "little")) for reg, at in places.items())
        low = stored[0][0] if stored else 0
        rows.append((offset, [base, *kept], [saved[reg] for reg in kept], low,
                     [(at - low, word) for at, word in stored]))

    def right(uc, pc):
        offset, regs, kept, low, stored = rows[bisect_right(starts, pc) - 1]
        frame, *now = uc.reg_read_batch(regs)
        if frame + offset != top or now != kept:
            return False
        words = uc.mem_read(top + low, -low) if stored else b""
        return all(words[at:at + 8] == word for at, word in stored)
    return right


def check_steps(machine, cpu, code, right, failures):
    """Stop at the first visit of each instruction, as a signal or a profiler can."""
    def step(uc, address, length, data):
        pc = address - BASE
        if pc in code.seen:
            return
        code.seen.add(pc)
        below = uc.reg_read(machine.sp) - machine.red_zone
        try:
            uc.mem_write(below - 64, b"\xa5" * 64)
        except u.UcError:
            pass  # Beyond the committed part of a Windows stack.
        if not right(uc, pc):
            failures.append(f"unwind row at {pc:#x}")
            uc.emu_stop()

    cpu.hook_add(u.UC_HOOK_CODE, step, begin=BASE, end=BASE + len(code) - 1)


def execute(machine, code, case, args, memory, mode, seed, calls):
    """Run compiled code. Callbacks take their signatures from the expected calls."""
    rng = random.Random(seed)
    cpu = u.Uc(*machine.setup)
    if machine.arch == "x86_64" and machine.features:
        cpu.ctl_set_cpu_model(x86.UC_CPU_X86_HASWELL)
    cpu.mem_map(BASE, STOP - BASE + 0x1000)
    if len(code) > STOP - BASE:
        raise ValueError("code is too large for the test layout")
    cpu.mem_map(DATA, 0x1000)
    cpu.mem_map(CALLBACK, 0x1000)
    committed = 0x1000 if machine.windows else 0x20000
    cpu.mem_map(TOP - committed, committed + 0x1000)
    cpu.mem_write(BASE, code)
    cpu.mem_write(DATA, memory)
    for i in range(16):
        cpu.mem_write(CALLBACK + 16 * i, machine.ret)
    if machine.arch == "aarch64":
        cpu.reg_write(arm.UC_ARM64_REG_CPACR_EL1, 3 << 20)
    elif machine.arch == "riscv64":
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 1 << 13)
        if machine.features:
            optional.install(cpu, code, BASE)
    wide = machine.arch == "x86_64"
    control, value = machine.rounding(mode)
    cpu.reg_write(control, value)
    value_of_mode = value & machine.rounding_mask

    def put(t, pieces, sp, value):
        value = joined(t, value)
        for place, kind, bit in pieces:
            size = {FIELD: 32, VECTOR: 128, COPY: 128}.get(kind) or BITS[kind]
            part = value >> bit & (1 << size) - 1
            if kind == COPY:
                # Above the stack arguments there is room for 64 of them.
                at = next(copies)
                cpu.mem_write(at, part.to_bytes(16, "little"))
                part = at
            word = machine.extended(kind, place, part, rng)
            if isinstance(place, tuple):
                cpu.mem_write(sp + place[1], word.to_bytes(8, "little")[:machine.stacked(kind)])
            else:
                cpu.reg_write(place, word)

    def get(t, pieces, sp):
        value = 0
        for place, kind, bit in pieces:
            if isinstance(place, tuple):
                word = int.from_bytes(cpu.mem_read(sp + place[1], machine.stacked(kind)), "little")
            else:
                word = cpu.reg_read(place) & (1 << (128 if kind == VECTOR else 64)) - 1
            if kind == COPY:
                if word % 16:
                    raise ValueError("misaligned private copy")
                # The callee owns the copy.
                at, word = word, int.from_bytes(cpu.mem_read(word, 16), "little")
                cpu.mem_write(at, rng.randbytes(16))
            value |= machine.narrowed(kind, place, word) << bit
        return has_nan(t, parted(t, value))

    large = case.result in BUFFERS
    types, args = case.blocks[0].params[large:], args[large:]
    buffer, places, size = machine.signature(types, case.result)
    guard, copies = rng.randbytes(64), iter(range(TOP - 0x400, TOP, 16))
    cpu.mem_write(RESULT, guard)
    if machine.arch == "aarch64":
        cpu.reg_write(arm.UC_ARM64_REG_X8, rng.getrandbits(64))
    if buffer:
        cpu.reg_write(buffer, RESULT)
    # The entry stack pointer leaves the caller's arguments above it.
    sp = TOP - 0x400 - ((size + 15) & ~15) - machine.pushed
    # The arguments and whatever lies between them belong to the callee.
    cpu.mem_write(sp + machine.pushed, rng.randbytes(size))
    for t, where, value in zip(types, places, args):
        put(t, where, sp + machine.pushed, value)
    cpu.reg_write(machine.sp, sp)
    if machine.pushed:
        cpu.mem_write(sp, STOP.to_bytes(8, "little"))
    else:
        link = arm.UC_ARM64_REG_X30 if machine.arch == "aarch64" else rv.UC_RISCV_REG_X1
        cpu.reg_write(link, STOP)
    saved = {reg: rng.getrandbits(64) for reg in machine.saved + machine.saved_floats}
    for reg, value in saved.items():
        cpu.reg_write(reg, value)
    events, failures = [], []
    if hasattr(code, "frame"):
        check_steps(machine, cpu, code, frame_step(code, sp + machine.pushed, saved), failures)
    elif hasattr(code, "rows"):
        caller = dict(saved)
        if not machine.pushed:
            caller[link] = STOP
        check_steps(machine, cpu, code, row_step(code, sp + machine.pushed, caller), failures)

    def callback(uc, address, length, data):
        try:
            index = (address - CALLBACK) // 16
            # The interpreter says which signature the next call has.
            if len(events) >= len(calls):
                raise ValueError("unexpected call")
            want, expected, _, result, named = calls[len(events)]
            params = [t for t, _ in expected]
            if want != index:
                raise ValueError(f"called {index}, expected {want}")
            at = cpu.reg_read(machine.sp)
            if (at + machine.pushed) % 16:
                raise ValueError("misaligned call")
            buffer, where, size = machine.signature(params, result, named)
            if buffer:
                buffer = cpu.reg_read(buffer)
                if buffer % 8:
                    raise ValueError("misaligned result address")
            if machine.windows and any(0 <= named <= i and t in FLOATS and cpu.reg_read(f) % 2 ** 64 != cpu.reg_read(r)
                                       for i, (t, f, r) in enumerate(zip(params, machine.floats, machine.ints))):
                raise ValueError("unnamed float is not in both registers")
            if wide and not machine.windows and named >= 0 and not machine.vectors <= cpu.reg_read(x86.UC_X86_REG_AL) <= 8:
                raise ValueError("AL does not count the vector registers")
            values = [(t, get(t, spots, at + machine.pushed)) for t, spots in zip(params, where)]
            shared = bytes(cpu.mem_read(DATA, SHARED))
            events.append((index, values, shared, result, named))
            cpu.mem_write(at + machine.pushed, rng.randbytes(size))
            for reg in machine.volatile:
                cpu.reg_write(reg, rng.getrandbits(64))
            kept = {reg: cpu.reg_read(reg) for reg in machine.saved_floats}
            for reg in machine.volatile_floats:
                cpu.reg_write(reg, rng.getrandbits(64 if machine.arch == "riscv64" else 128))
            for reg, value in kept.items() if machine.arch == "aarch64" else ():
                quad = machine.volatile_floats[machine.saved_floats.index(reg) + 8]
                cpu.reg_write(quad, value | rng.getrandbits(64) << 64)
            n, touched = reply(index, values, shared)
            cpu.mem_write(DATA + touched, bytes([shared[touched] ^ 0xff]))
            if buffer:
                value = joined(result, reply_value(n, result))
                try:
                    cpu.mem_write(buffer, value.to_bytes(SIZE[result], "little"))
                except u.UcError:
                    raise ValueError("invalid result address") from None
                if wide:
                    cpu.reg_write(x86.UC_X86_REG_RAX, buffer)
            elif result != VOID:
                put(result, machine.returned(result), 0, reply_value(n, result))
            back = desktop.word(cpu, at) if machine.pushed else cpu.reg_read(link)
            if result == BOOL and back == STOP:
                # After a tail call, the callee defines the upper bits.
                cpu.reg_write(machine.returned(result)[0][0], reply_value(n, result))
        except ValueError as error:
            failures.append(str(error))
            uc.emu_stop()

    if machine.arch == "riscv64":
        box_singles(cpu, code, failures)
    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=CALLBACK, end=CALLBACK + 255)
    trapped, bottom = [], TOP - committed

    def commit(uc, access, address, size, value, data):
        """Windows adds one stack page at a time, when its guard page is touched."""
        nonlocal bottom
        if not bottom - 0x1000 <= address < bottom or bottom <= TOP - 0x20000:
            return False
        bottom -= 0x1000
        uc.mem_map(bottom, 0x1000)
        return True

    def interrupt(uc, number, data):
        trapped.append(number)
        uc.emu_stop()

    cpu.hook_add(u.UC_HOOK_INTR, interrupt)
    if machine.windows:
        cpu.hook_add(u.UC_HOOK_MEM_READ_UNMAPPED | u.UC_HOOK_MEM_WRITE_UNMAPPED, commit)
    try:
        cpu.emu_start(BASE, STOP, count=2_000_000)
    except u.UcError as error:
        if error.errno not in (u.UC_ERR_INSN_INVALID, u.UC_ERR_EXCEPTION):
            raise ValueError(str(error)) from error
        trapped.append(error.errno)
    if failures:
        raise ValueError(failures[0])
    if not trapped and cpu.reg_read(machine.pc) != STOP:
        raise ValueError("did not return")
    # A trap leaves the frames of Windows and macOS in place for the unwinder.
    framed = trapped and hasattr(code, "frame")
    if not framed and cpu.reg_read(machine.sp) != sp + (0 if trapped else machine.pushed):
        raise ValueError("stack pointer not restored")
    if cpu.reg_read(control) & machine.rounding_mask != value_of_mode:
        raise ValueError("rounding mode changed")
    for reg, value in saved.items():
        if not framed and cpu.reg_read(reg) != value:
            raise ValueError(f"saved register {reg} changed")
    if trapped:
        outcome = ("trap", *(cpu.reg_read(r) for r in machine.ints[:2]))
    elif large or buffer:
        t, left = case.result, bytes(cpu.mem_read(RESULT, 64))
        used = SIZE[t] if buffer else 0
        if left[used:] != guard[used:]:
            raise ValueError("wrote outside the result")
        if wide and cpu.reg_read(x86.UC_X86_REG_RAX) != RESULT:
            raise ValueError("RAX does not hold the result address")
        outcome = "return", (has_nan(t, parted(t, int.from_bytes(left[:used], "little"))) if buffer
                             else get(t, machine.returned(t), sp))
    else:
        t = case.result
        outcome = "return", get(t, machine.returned(t), sp)
    return outcome, bytes(cpu.mem_read(DATA, SHARED)), events


def compile_cases(machine, cases, directory):
    """Symbols per case index and messages for the ones that failed."""
    target = machine.target
    path = Path(directory) / f"{machine.name}.txt"
    path.write_text("\n".join(map(encode, cases)) + "\n")
    try:
        run = subprocess.run(["target/test-matrix", target, path], capture_output=True, timeout=60 + len(cases))
        failure = run.returncode and "compiler failed: " + run.stderr.decode(errors="replace")[-600:]
    except subprocess.TimeoutExpired:
        failure = "compiler timeout"
    if failure:
        if len(cases) == 1:
            return {}, {f"c0_{kind}": failure for kind in range(len(VARIANTS))}
        symbols, errors = {}, {}
        # Separate the failing case from the rest of the batch.
        half = len(cases) // 2
        for start, part in ((0, cases[:half]), (half, cases[half:])):
            good, bad = compile_cases(machine, part, directory)
            for source, out in ((good, symbols), (bad, errors)):
                for name, value in source.items():
                    i, kind = name[1:].split("_")
                    out[f"c{int(i) + start}_{kind}"] = value
        return symbols, errors
    obj = Path(directory) / f"{machine.name}.o"
    obj.write_bytes(run.stdout)
    errors = dict(line.split(" ", 1) for line in run.stderr.decode().splitlines())
    if len(errors) == len(VARIANTS) * len(cases):
        return {}, errors  # There is no section to read.
    if machine.arch == WASM:
        return machine.load(obj), errors
    if callable(read := MACHINES[machine.name]):
        bodies = read(obj)
    else:
        if machine.arch == "riscv64":
            rv64_isa.check(obj)
        bodies = functions(obj, read)
        frame_rows(machine, obj, bodies)
    for body in bodies.values():
        body.seen = set()
    return bodies, errors


def check_code(machine, code, case, seed, runs, wanted=None):
    for run in runs:
        args, memory, mode = inputs(case, seed, run)
        if machine.arch == WASM:
            mode = "nearest"
        want = wanted[run] if wanted else interpret(case, args, memory, mode)
        try:
            if machine.arch == WASM:
                got = machine.execute(code, case, args, memory, want[2])
                # The reason of a trap does not leave the module.
                if want[0][0] == got[0][0] == "trap":
                    want = got[:1] + want[1:]
            else:
                got = execute(machine, code, case, args, memory, mode, seed * 31 + run, want[2])
        except ValueError as error:
            return run, "execution", str(error)
        # Report the earliest visible difference: calls see memory as it was.
        for label, a, b in zip(("calls", "memory", "outcome"), want[::-1], got[::-1]):
            if a != b:
                if label == "calls":
                    i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
                    a, b = a[i:i + 1], b[i:i + 1]
                elif label == "memory":
                    i = next(i for i in range(SHARED) if a[i] != b[i])
                    a, b = (i, a[i & ~7:(i & ~7) + 8].hex()), (i, b[i & ~7:(i & ~7) + 8].hex())
                return run, label, f"expected {a}, got {b}"
    return None


def reductions(case):
    """Smaller cases with the same entry signature."""
    def edit(change):
        smaller = copy.deepcopy(case)
        change(smaller)
        return smaller

    if case.inner:
        if not any(node[0] == "inline" for b in case.blocks for node in b.nodes):
            yield edit(lambda c: setattr(c, "inner", None))
        for body in reductions(case.inner):
            yield edit(lambda c: setattr(c, "inner", body))
    reached = {e[0] for b in case.blocks for e in edges_of(b.exit)}
    for index in range(1, len(case.blocks)):
        if index in reached:
            continue

        def drop(c):
            del c.blocks[index]
            for b in c.blocks:
                b.exit = map_exit(b.exit, lambda v: v, lambda e: (e[0] - (e[0] > index), e[1]))

        yield edit(drop)
    for index, b in enumerate(case.blocks):
        targets = edges_of(b.exit)
        types = types_of(b)
        if len(targets) > 1:
            for e in targets:
                yield edit(lambda c: setattr(c.blocks[index], "exit", ("jump", copy.deepcopy(e))))
        if b.exit[0] == "switch":
            for i in range(4, len(b.exit)):
                yield edit(lambda c: setattr(c.blocks[index], "exit", b.exit[:i] + b.exit[i + 1:]))
        if targets and "result" in b.roles:
            yield edit(lambda c: setattr(c.blocks[index], "exit", ("return", b.roles["result"])))
        if targets and case.result in types:
            last = len(types) - 1 - types[::-1].index(case.result)
            yield edit(lambda c: setattr(c.blocks[index], "exit", ("return", last)))
    for index, b in enumerate(case.blocks):
        types = types_of(b)
        used = set().union(exit_refs(b.exit), *map(refs, b.nodes))
        for i in reversed(range(len(b.nodes))):
            old = len(b.params) + i
            earlier = [v for v in range(old) if types[v] == types[old] and v not in private(b)]
            for replace in (earlier[-1:] + earlier[:1] if old in used else [old]):
                def remap(v):
                    return replace if v == old else v - (v > old)

                def remove(c):
                    target = c.blocks[index]
                    del target.nodes[i]
                    target.nodes = [renamed(node, remap) for node in target.nodes]
                    target.exit = map_exit(target.exit, remap, lambda e: (e[0], [*map(remap, e[1])]))

                yield edit(remove)
    # Drop a parameter that no longer has any use inside its block.
    for index, b in enumerate(case.blocks[1:], 1):
        used = set().union(exit_refs(b.exit), *map(refs, b.nodes))
        for i in reversed(range(len(b.params))):
            if i in used:
                continue

            def shift(v):
                return v - (v > i)

            def forget(c):
                target = c.blocks[index]
                del target.params[i]
                target.roles = {k: shift(v) for k, v in target.roles.items() if v != i}
                target.nodes = [renamed(node, shift) for node in target.nodes]
                target.exit = map_exit(target.exit, shift, lambda e: (e[0], [*map(shift, e[1])]))
                for source in c.blocks:
                    source.exit = map_exit(source.exit, lambda v: v, lambda e: (
                        e[0], e[1][:i] + e[1][i + 1:] if e[0] == index else e[1]))

            yield edit(forget)


def private(b):
    """Addresses that differ between targets and must not become plain values."""
    return {b.roles.get("result"), *(
        i for i, node in enumerate(b.nodes, len(b.params))
        if node[0] == "slot" or node[0] == "call" and node[4] in BUFFERS)}


def refs(node):
    out = {node[i] for i in operand_ids(node)}
    if node[0] in ("call", "inline"):
        out.update(node[2] if node[0] == "call" else node[1])
    return out


def exit_refs(exit):
    out = set()
    map_exit(exit, out.add, lambda e: out.update(e[1]))
    return out


def renamed(node, remap):
    node = list(node)
    for i in operand_ids(node):
        node[i] = remap(node[i])
    if node[0] in ("call", "inline"):
        at = 2 if node[0] == "call" else 1
        node[at] = tuple(map(remap, node[at]))
    return tuple(node)


def split_wide(case):
    """A fixed case that passes each I128 as two words, for an ABI without a rule for it."""
    pair = next(t for t in m.LARGE if m.FIELDS[t] == (I64, I64))
    assert case.vectors and not any(e[0] == 0 for b in case.blocks for e in edges_of(b.exit))
    blocks = []
    for old in case.blocks:
        b = m.Block(list(old.params))
        ids = [*range(len(old.params))]
        if not blocks:
            b.params = [x for t in old.params for x in ([I64, I64] if t == I128 else [t])]
            ids = [i + old.params[:i].count(I128) for i in ids]
            ids = [b.push("join", v, v + 1) if t == I128 else v for v, t in zip(ids, old.params)]
        for node in old.nodes:
            node = renamed(node, ids.__getitem__)
            if node[0] == "call":
                _, pointer, args, params, result, named = node
                words = [[b.push("word", v, k) for k in (0, 1)] if t == I128 else [v] for v, t in zip(args, params)]
                params = [x for t in params for x in ((I64, I64) if t == I128 else (t,))]
                node = "call", pointer, tuple(sum(words, [])), tuple(params), pair if result == I128 else result, named
            got = b.push(*node)
            if node[0] == "call" and result == I128:
                got = b.push("join", b.push("word", got, 0), b.push("word", got, 1))
            ids.append(got)
        b.exit = map_exit(old.exit, ids.__getitem__, lambda e: (e[0], [ids[v] for v in e[1]]))
        if b.exit[0] == "return" and case.result == I128:
            b.exit = "return", b.push("words", *(b.push("word", b.exit[1], k) for k in (0, 1)))
        blocks.append(b)
    vectors = [([x for v, t in zip(args, case.blocks[0].params)
                 for x in ((v & (1 << 64) - 1, v >> 64) if t == I128 else (v,))], *rest)
               for args, *rest in case.vectors]
    return m.Case(blocks, pair if case.result == I128 else case.result, vectors)


def adapted(machine, batch):
    """Add a program with an accepted signature for each one that the target rejects."""
    for title, seed, case, runs in batch:
        rejected = m.in_signatures(case) & machine.banned
        yield title, seed, case, runs, bool(rejected)
        if rejected:
            case = split_wide(case) if case.vectors else generate(seed, machine.banned)
            assert not m.in_signatures(case) & machine.banned
            yield title, seed, case, runs, False


def valid(case, seed, run):
    try:
        interpret(case, *inputs(case, seed, run))
        return True
    except (ValueError, IndexError, KeyError, TypeError):
        return False


def shrink(machine, case, seed, run, label, kind, directory, spoil=lambda case: case):
    """Keep any smaller case that still fails with the same label."""
    def fails(symbols, errors, i, candidate):
        name = f"c{i}_{kind}"
        if label == "compile":
            return name in errors
        if name not in symbols:
            return False
        failure = check_code(machine, symbols[name], candidate, seed, (run,))
        return failure is not None and failure[1] == label

    while True:
        found = None
        pending = (c for c in reductions(case) if valid(c, seed, run))
        while batch := list(islice(pending, 32)):
            symbols, errors = compile_cases(machine, [spoil(c) for c in batch], directory)
            found = next((c for i, c in enumerate(batch) if fails(symbols, errors, i, c)), None)
            if found:
                break
        if not found:
            return case
        case = found


def spoiled(change):
    """Compile something other than what the interpreter runs."""
    def apply(case):
        out = copy.deepcopy(case)
        for b in out.blocks:
            b.nodes = [change(node) for node in b.nodes]
            if b.exit[0] == "trap":
                b.exit = change(b.exit)
        return out
    return apply


# Each corruption must be reported under the given label on every target.
PROBES = {
    "subtraction": ("memory", lambda n: ("apply", "add", *n[2:]) if n[:2] == ("apply", "sub") else n),
    "arguments": ("calls", lambda n: (*n[:2], (n[2][1], n[2][0], *n[2][2:]), *n[3:]) if n[0] == "call" else n),
    "offset": ("memory", lambda n: (*n[:2], n[2] + 8, n[3]) if n[0] == "store" else n),
    "trap": ("outcome", lambda n: ("trap", n[2], n[1]) if n[0] == "trap" else n),
}


def probe_boxing(machine):
    """Hand-written RV64 code that clears the upper half of an F32 register."""
    clear = (0xe00502d3,  # fmv.x.w t0, fa0
             0x02029293,  # slli t0, t0, 32
             0x0202d293,  # srli t0, t0, 32
             0xf2028553)  # fmv.d.x fa0, t0
    returned = m.Block([F32])
    returned.exit = ("return", 0)
    added = m.Block([F32])
    added.exit = ("return", added.push("float", "add", 0, 0))
    called = m.Block([F32, I64])
    called.exit = ("return", called.push("call", 1, (0,), (F32,), F32, -1))
    args = [0x3f800000, CALLBACK]
    ret, fadd, jump = 0x00008067, 0x00a57553, 0x00050067  # fadd.s fa0, fa0, fa0 and jr a0
    boxed = "F32 is not NaN-boxed"
    for b, body, reason in ((returned, (ret,), boxed), (called, (jump,), boxed),
                            (added, (fadd, ret), "F32 operand f10 is not NaN-boxed at 0x10")):
        case = m.Case([b], F32, [(args[:len(b.params)], bytes(SHARED), "nearest")])
        intact, damaged = (check_code(machine, struct.pack(f"<{len(c)}I", *c), case, 0, (0,))
                           for c in (body, clear + body))
        if intact or damaged != (0, "execution", reason):
            raise RuntimeError(f"riscv64 missed the boxing probe: {intact}, {damaged}")


def probe_windows(machine):
    """Hand-written code that breaks one rule of Windows x64 at a time."""
    same, called = m.Block([I64]), m.Block([I64, I64])
    same.exit = ("return", 0)
    called.exit = ("return", called.push("call", 1, (0,), (I64,), I64, -1))
    keep = bytes.fromhex("48 89 c8 c3")  # mov rax, rcx; ret
    for name, b, good, bad, label in (
            ("red zone", same, keep, "48 89 4c 24 f8 48 8b 44 24 f8 c3", "outcome"),
            ("guard page", same, keep, "48 89 8c 24 00 e0 ff ff 48 89 c8 c3", "execution"),
            ("XMM6", same, keep, "0f 57 f6 48 89 c8 c3", "execution"),
            # sub rsp; call rdx; add rsp; ret, with and without room for four registers
            ("home area", called, bytes.fromhex("48 83 ec 28 ff d2 48 83 c4 28 c3"),
             "48 83 ec 08 ff d2 48 83 c4 08 c3", "execution")):
        case = m.Case([b], I64, [([5, CALLBACK][:len(b.params)], bytes(SHARED), "nearest")])
        found = []
        for code in (good, bytes.fromhex(bad)):
            body = desktop.Body(code)
            if b is same:  # A leaf without unwind codes.
                body.frame, body.seen = desktop.WindowsFrame(b"\1\0\0\0", 0), set()
            found.append(check_code(machine, body, case, 0, (0,)))
        if found[0] or not found[1] or found[1][1] != label:
            raise RuntimeError(f"{machine.name} missed the {name} probe: {found}")


def damaged_rows(code):
    """Lose the saved registers, or every row after the first."""
    rows = code.rows
    saves = next(i for i, row in enumerate(rows) if len(row[3]) == max(len(r[3]) for r in rows))
    for damaged in (rows[:saves] + [(*rows[saves][:3], {}), *rows[saves + 1:]], rows[:1]):
        code.rows = damaged
        yield


def probe_unwind(machine, directory):
    """Every kind of damage to the unwind information must be reported."""
    case = m.early(True, False)
    symbols, errors = compile_cases(machine, [case], directory)
    assert not errors, errors
    code = symbols["c0_0"]
    for _ in code.frame.damaged() if hasattr(code, "frame") else damaged_rows(code):
        code.seen = set()
        failures = [check_code(machine, code, case, 0, (run,)) for run in range(len(case.vectors))]
        if not any(f and f[2].startswith("unwind row") for f in failures):
            raise RuntimeError(f"{machine.name} missed the unwind probe: {failures}")


def probe(machine, directory):
    """Prove that the comparison notices damage and that reduction keeps it."""
    if machine.arch == "riscv64":
        probe_boxing(machine)
    if machine.arch != WASM:
        if machine.windows:
            probe_windows(machine)
        probe_unwind(machine, directory)
    good = m.checked_join(I64, "s", "add", True)
    for name, (label, change) in PROBES.items():
        if name == "trap" and machine.arch == WASM:
            continue
        spoil = spoiled(change)
        symbols, errors = compile_cases(machine, [spoil(good)], directory)
        assert not errors, errors
        for kind in range(len(VARIANTS)):
            failures = [check_code(machine, symbols[f"c0_{kind}"], good, 0, (run,))
                        for run in range(0, len(good.vectors), 6)]
            if not any(f and f[1] == label for f in failures):
                raise RuntimeError(f"{machine.name} missed the {name} probe: {failures}")

    # Only the corrupted subtraction should survive among the other nodes.
    b = m.Block([I64, I64])
    for i in range(12):
        b.push("apply", ("xor", "sub", "mul")[i % 3], i, i + 1)
    b.exit = ("return", 13)
    args = [0x123456789abcdef, 0x777777777777777]
    case = m.Case([b], I64, [(args, bytes(SHARED), "nearest")])
    small = shrink(machine, case, 0, 0, "outcome", 0, directory, spoiled(PROBES["subtraction"][1]))
    if len(small.blocks[0].nodes) != 1:
        raise RuntimeError(f"{machine.name} did not reduce the probe:\n{describe(small)}")


def describe(case):
    lines = [f"result {m.NAMES[case.result]}"]
    for i, b in enumerate(case.blocks):
        lines.append(f"block {i}: " + ", ".join(f"v{j} {m.NAMES[t]}" for j, t in enumerate(b.params)))
        types = types_of(b)
        for j, node in enumerate(b.nodes, len(b.params)):
            lines.append(f"  v{j} {m.NAMES[types[j]]} = " + " ".join(map(str, node)))
        lines.append("  " + " ".join(map(str, b.exit)))
    if case.inner:
        lines += ["inlined body:", describe(case.inner)]
    return "\n".join(lines)


def check_batch(machine, batch, directory, keep_going, counts):
    if machine.arch == WASM:
        batch = [(*row, False) for row in batch if matrix_wasm.supported(row[2])]
    else:
        batch = [*adapted(machine, batch)]
    if not batch:
        return 0
    symbols, errors = compile_cases(machine, [case for _, _, case, _, _ in batch], directory)
    failed = 0
    for i, (title, seed, case, runs, rejected) in enumerate(batch):
        wanted = []
        for run in runs:
            args, memory, mode = inputs(case, seed, run)
            wanted.append(interpret(case, args, memory, "nearest" if machine.arch == WASM else mode))
        counts["rejected"] += rejected
        for outcome, _, events in () if rejected else wanted:
            counts[outcome[0]] += 1
            counts["calls"] += len(events)
        for kind, variant in enumerate(VARIANTS):
            name = f"c{i}_{kind}"
            if rejected and REJECTED.fullmatch(errors.get(name, "")):
                continue
            # A pass may remove the part with the rejected signature.
            if name in symbols and not (rejected and kind == 0):
                failure = check_code(machine, symbols[name], case, seed, runs, wanted)
            elif name in symbols:
                failure = 0, "signature", "compiled instead of Error::Unsupported"
            else:
                failure = 0, "compile", errors.get(name, "missing symbol")
            if not failure:
                continue
            failed += 1
            run, label, reason = failure
            print(f"{machine.target} {title} input {run}, {variant}, {label}: {reason}", flush=True)
            if keep_going:
                continue
            smaller = case if label == "signature" else shrink(machine, case, seed, run, label, kind, directory)
            print(describe(smaller))
            raise SystemExit("Reduced case above. For a random case, repeat with"
                             f" --arch {machine.target} --random-only --seed {seed} --count 1.")
    return failed


def target_name(text):
    if text.split("+")[0] not in (*MACHINES, WASM):
        raise argparse.ArgumentTypeError(f"unknown target {text}")
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--runs", type=int, default=4, help="inputs per case")
    parser.add_argument("--keep-going", action="store_true", help="list every failing seed")
    parser.add_argument("--random-only", action="store_true", help="skip probes and fixed cases")
    parser.add_argument("--arch", type=target_name, action="append",
                        help="a target name, optionally with CPU features such as riscv64+zbb")
    opts = parser.parse_args()
    seeds = range(opts.seed, opts.seed + opts.count)
    named = [] if opts.random_only else list(m.fixed())
    cases = ((f"seed {seed}", seed, generate(seed), range(opts.runs)) for seed in seeds)
    batches = [[(name, 0, case, range(len(case.vectors))) for name, case in named]] if named else []
    batches = chain(batches, iter(lambda: list(islice(cases, 200)), []))
    machines = [matrix_wasm.Wasm(arch) if arch.split("+")[0] == WASM else Machine(arch)
                for arch in opts.arch or (*MACHINES, WASM)]
    counts = {"return": 0, "trap": 0, "calls": 0, "rejected": 0}
    failed = 0
    with tempfile.TemporaryDirectory(dir="target") as directory:
        if named:
            for machine in machines:
                probe(machine, directory)
        for batch in batches:
            for machine in machines:
                failed += check_batch(machine, batch, directory, opts.keep_going, counts)
    if failed:
        raise SystemExit(f"{failed} failures")
    print(f"{', '.join(machine.target for machine in machines)}: {len(named)} fixed cases and seeds"
          f" {seeds[0]}..{seeds[-1]} passed: {counts['return']} returns,"
          f" {counts['trap']} traps and {counts['calls']} calls per variant."
          + (f" {counts['rejected']} signatures rejected." if counts["rejected"] else ""))


if __name__ == "__main__":
    main()
