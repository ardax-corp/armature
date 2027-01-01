"""Check frame rows, source lines and recorded sites while branches grow.

Every path runs in Unicorn. Before each instruction the DWARF row for that
address must recover the canonical frame address, the return address and the
caller's frame pointer from the live registers.
"""
from bisect import bisect_right
from concurrent.futures import ThreadPoolExecutor
from itertools import product
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

TEXT, STUBS, STOP, TOP = 0x1000000, 0x7000000, 0x7100000, 0x8000000
NAMES = ("prepare", "callback", "check", "finish", "data")
STUB = {name: STUBS + 64 * i for i, name in enumerate(NAMES)}
# Calls that belong to each source line of the two functions.
LINES = {("grown", "prepare"): 2, ("grown", "callback"): 3, ("grown", "check"): 4,
         ("grown", "finish"): 7, ("after", "finish"): 21}
FRAME, RETURN = 0x1122334455667788, STOP


class Target:
    def __init__(self, arch):
        self.arch = arch
        if arch == "x86_64":
            self.mode = u.UC_ARCH_X86, u.UC_MODE_64
            self.args = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI
            self.result, self.sp, self.pc = x86.UC_X86_REG_RAX, x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
            self.names = {"RSP": self.sp, "RBP": x86.UC_X86_REG_RBP}
            self.frame, self.link, self.ret, self.trap = "RBP", "RIP", b"\xc3", b"\x0f\x0b"
            self.sweep = range(24, 56)
        elif arch == "aarch64":
            self.mode = u.UC_ARCH_ARM64, u.UC_MODE_ARM
            self.args = arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1
            self.result, self.sp, self.pc = self.args[0], arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
            self.names = {"WSP": self.sp, "W29": arm.UC_ARM64_REG_FP, "W30": arm.UC_ARM64_REG_LR}
            self.frame, self.link = "W29", "W30"
            self.ret, self.trap = bytes.fromhex("c0035fd6"), bytes.fromhex("000020d4")
            self.sweep = (20, *range(262128, 262140))
        else:
            self.mode = u.UC_ARCH_RISCV, u.UC_MODE_RISCV64
            self.args = rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1
            self.result, self.sp, self.pc = self.args[0], rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
            self.names = {"X2": self.sp, "X8": rv.UC_RISCV_REG_FP, "X1": rv.UC_RISCV_REG_RA}
            self.frame, self.link = "X8", "X1"
            self.ret, self.trap = bytes.fromhex("67800000"), bytes.fromhex("73001000")
            self.sweep = (*range(1000, 1024), 200000)


def frame_rows(path):
    """Map each FDE to the sorted rows that LLVM recovers from it."""
    text = subprocess.check_output([os.getenv("LLVM_DWARFDUMP", "llvm-dwarfdump"), "--eh-frame", path], text=True)
    found = []
    for entry in re.split(r"\n(?=[0-9a-f]{8} )", text):
        bounds = re.search(r"FDE cie=.* pc=([0-9a-f]+)\.\.\.([0-9a-f]+)", entry)
        if not bounds:
            continue
        rows = []
        for pc, base, offset, rules in re.findall(r"^  (0x[0-9a-f]+): CFA=(\w+?)([+-]\d+)?: (.*)$", entry, re.M):
            saved = dict(rule.split("=", 1) for rule in rules.split(", "))
            rows.append((int(pc, 16), base, int(offset or 0), saved))
        found.append((int(bounds[1], 16), int(bounds[2], 16), rows))
    return sorted(found)


def line_rows(path):
    text = subprocess.check_output([os.getenv("LLVM_DWARFDUMP", "llvm-dwarfdump"), "--debug-line", path], text=True)
    return [(int(pc, 16), int(line)) for pc, line in
            re.findall(r"^(0x\w+)\s+(\d+)\s+1\s+.*is_stmt$", text, re.M)]


def read_map(text):
    facts = {}
    for line in text.splitlines():
        kind, *rest = line.split()
        facts.setdefault(kind, []).append([int(x) if x.isdigit() else x for x in rest])
    return facts


class Image:
    """A linked object, its debug tables and a CPU that checks both."""

    def __init__(self, target, work, count):
        self.target = target
        obj, exe = work / f"{count}.o", work / f"{count}"
        emit = ["target/branch-metadata", target.arch, str(count)]
        obj.write_bytes(subprocess.check_output([*emit, "object"]))
        self.facts = read_map(subprocess.check_output([*emit, "positions"], text=True))
        symbols = [f"--defsym={name}={at}" for name, at in STUB.items()]
        subprocess.run([os.getenv("LD_LLD", "ld.lld"), "-static", "--no-relax", "-e", "grown",
                        f"-Ttext={TEXT:#x}", *symbols, obj, "-o", exe], check=True)
        data = exe.read_bytes()
        self.cpu = u.Uc(*target.mode)
        self.cpu.mem_map(0, TOP)
        start, stride, number = struct.unpack_from("<Q", data, 32)[0], *struct.unpack_from("<HH", data, 54)
        for i in range(number):
            kind, _, offset, address, _, size = struct.unpack_from("<IIQQQQ", data, start + i * stride)
            if kind == 1:
                self.cpu.mem_write(address, data[offset:offset + size])
        for at in STUB.values():
            self.cpu.mem_write(at, target.ret)
        self.frames = frame_rows(exe)
        self.lines = line_rows(exe)
        self.entry = {name: TEXT + offset for name, offset in self.facts["start"]}
        assert [f[0] for f in self.frames] == sorted(self.entry.values()), "function starts"
        self.size = self.frames[0][1] - TEXT
        self.check_tables()

    def check_tables(self):
        """Object lines, recorded rows and PC map lookups are the same table."""
        names = "grown", "after"
        rows = [(self.entry[names[i]] + at, line) for i, at, line in self.facts["row"]]
        assert rows == self.lines, "line table"
        for pc, name, offset, *line in self.facts["lookup"]:
            assert self.entry[name] + offset == TEXT + pc
            before = [n for at, n in rows if self.entry[name] <= at <= TEXT + pc]
            assert line == before[-1:], "PC map lookup"

    def line(self, pc):
        i = bisect_right(self.lines, (pc, 1 << 32)) - 1
        return self.lines[i][1]

    def unwind(self, pc):
        t, cpu = self.target, self.cpu
        start, end, rows = next(f for f in self.frames if f[0] <= pc < f[1])
        _, base, offset, saved = rows[bisect_right([r[0] for r in rows], pc) - 1]
        cfa = cpu.reg_read(t.names[base]) + offset
        assert cfa == TOP - 4096, f"frame address at {pc - TEXT:#x}"
        for name, want in ((t.frame, FRAME), (t.link, RETURN)):
            rule = saved.get(name, "same")
            if rule == "same":
                value = cpu.reg_read(t.names[name])
            else:
                at = re.fullmatch(r"\[CFA([+-]\d+)\]", rule)
                value = struct.unpack("<Q", cpu.mem_read(cfa + int(at[1]), 8))[0]
            assert value == want, f"{name} at {pc - TEXT:#x}"

    def run(self, name, args, results):
        """Return the stubs reached, or the trap, with the calling address."""
        t, cpu, events, failure = self.target, self.cpu, [], []
        last, starts = [0, 0], {at for at, _ in self.lines}

        def step(_, pc, size, __):
            try:
                if pc >= STUBS:
                    callee = next(n for n, at in STUB.items() if at == pc)
                    assert cpu.reg_read(t.sp) % 16 == (8 if t.arch == "x86_64" else 0), "stack alignment"
                    assert last[0] + last[1] == (struct.unpack("<Q", cpu.mem_read(cpu.reg_read(t.sp), 8))[0]
                                                 if t.arch == "x86_64" else cpu.reg_read(t.names[t.link]))
                    events.append((callee, last[0]))
                    cpu.reg_write(t.result, results.get(callee, 0))
                    return
                # A taken branch can only enter a block, which starts a line.
                # The middle of a long gap is not traced.
                if last[0] and last[0] + last[1] not in (pc, TEXT + 256):
                    assert pc in starts, f"branch target {pc - TEXT:#x}"
                self.unwind(pc)
                last[:] = pc, size
            except BaseException as error:
                failure.append(error)
                cpu.emu_stop()

        done = TEXT + max(at for i, at, _ in self.facts["row"] if i == 0)
        hooks = [cpu.hook_add(u.UC_HOOK_CODE, step, None, lo, hi) for lo, hi in
                 ((TEXT, TEXT + 255), (max(TEXT + 256, done - 64), TEXT + self.size + 256), (STUBS, STUBS + 4096))]
        for reg, value in zip(t.args, args):
            cpu.reg_write(reg, value)
        top = TOP - 4096
        if t.arch == "x86_64":
            top -= 8
            cpu.mem_write(top, struct.pack("<Q", RETURN))
        else:
            cpu.reg_write(t.names[t.link], RETURN)
        cpu.reg_write(t.sp, top)
        cpu.reg_write(t.names[t.frame], FRAME)
        try:
            cpu.emu_start(self.entry[name], STOP, count=1000000)
        except u.UcError:
            pc = cpu.reg_read(t.pc)
            assert cpu.mem_read(pc, len(t.trap)) == t.trap, f"fault at {pc:#x}"
            events.append(("trap", pc))
        for hook in hooks:
            cpu.hook_del(hook)
        if failure:
            raise failure[0]
        if events[-1][0] != "trap":
            assert cpu.reg_read(t.pc) == STOP and cpu.reg_read(t.sp) == TOP - 4096
        return events

    def check(self):
        t, sites = self.target, {name: TEXT + at for name, at in self.facts["symbol"]}
        seen = set()
        for less, callback, check in product((0, 1), repeat=3):
            path = ["callback"] if less else ["prepare"]
            if not (less and callback):
                path.append("check")
                path.append("finish" if check else "trap")
            else:
                path.append("finish")
            results = {"callback": callback * 5, "check": check}
            events = self.run("grown", (1, 2) if less else (2, 1), results)
            assert [name for name, _ in events] == path, events
            for name, pc in events:
                seen.add(name)
                if name == "trap":
                    assert self.line(pc) == 6
                    assert self.facts["trap"] == [[23, pc + len(t.trap) - TEXT]], "trap position"
                    continue
                assert self.line(pc) == LINES["grown", name], f"line of {name}"
                if name == "callback":
                    assert self.facts["call"] == [[11, pc - TEXT]], "call position"
                    assert self.line(sites[name]) == 3 and sites[name] < pc
                else:
                    # RV64 calls are an AUIPC followed by the JALR.
                    assert sites[name] == pc - (4 if t.arch == "riscv64" else 0), f"{name} site"
        assert seen == {"prepare", "callback", "check", "finish", "trap"}
        (name, pc), = self.run("after", (1,), {})
        assert name == "finish" and self.line(pc) == 21
        # The watched value starts at the first instruction after its address.
        (start, end), = self.facts["scope"]
        assert (TEXT + start, 7) in self.lines and sites["data"] < TEXT + start < TEXT + end <= sites["finish"]


def check(target, count):
    with tempfile.TemporaryDirectory(dir="target") as name:
        image = Image(target, Path(name), count)
        image.check()
        return image.size - (3 if target.arch == "x86_64" else 4) * count


for arch in sys.argv[1:] or ("x86_64", "aarch64", "riscv64"):
    target = Target(arch)
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        sizes = list(pool.map(lambda count: check(target, count), target.sweep))
    # Padding is the only other difference, so an extra byte is a wider branch.
    assert sizes == sorted(sizes) and len(set(sizes)) > 1, sizes
    print(f"{arch}: positions and unwind rows passed for {len(sizes)} gaps, "
          f"{len(set(sizes))} branch layouts")
