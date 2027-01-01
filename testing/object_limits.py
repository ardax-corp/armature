"""Link objects that sit at a format limit and read every address back."""
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

WORD = (1 << 64) - 1
STOP, TOP = 0x1000, 0x8000  # below every image base
ADDENDS = (0, 1, -1, 127, -128, 0x7fffffff, 0x80000000, -0x80000000, -0x80000001,
           0xffffffff, 0x100000000, 0x7ffffffff000, -0x7ffffffff000)
# COFF keeps a 16-bit relocation count and moves larger counts into an extra
# record. A framed function adds three .pdata relocations, a function with
# source lines four in .debug$S. The other formats store wide counts.
SITES = (65534, 65535, 65536)
FUNCTIONS = (21844, 21845, 21846)
LINES = (16383, 16384)

Platform = namedtuple("Platform", "target triple isa linker")
PLATFORMS = (
    Platform("x86_64", "x86_64-linux-gnu", "x86_64", "elf"),
    Platform("aarch64", "aarch64-linux-gnu", "arm64", "elf"),
    Platform("riscv64", "riscv64-linux-gnu", "riscv64", "elf"),
    Platform("x86_64-macos", "x86_64-apple-macos11", "x86_64", "macho"),
    Platform("aarch64-macos", "arm64-apple-macos11", "arm64", "macho"),
    Platform("x86_64-windows", "x86_64-pc-windows-msvc", "x86_64", "coff"),
)
CPUS = {
    "x86_64": (u.UC_ARCH_X86, u.UC_MODE_64, x86.UC_X86_REG_RSP, x86.UC_X86_REG_RAX, None),
    "arm64": (u.UC_ARCH_ARM64, u.UC_MODE_ARM, arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_LR),
    "riscv64": (u.UC_ARCH_RISCV, u.UC_MODE_RISCV64, rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_RA),
}


def tool(variable, name):
    versions = ":".join(map(str, Path("/usr/lib").glob("llvm-*/bin")))
    path = os.getenv(variable) or shutil.which(name) or shutil.which(name, path=versions)
    if not path:
        target = subprocess.check_output(["rustc", "--print", "target-libdir"], text=True).strip()
        path = str(Path(target).parent / "bin/gcc-ld" / name)
    return path


def output(*command):
    return subprocess.check_output([*map(str, command)], text=True)


class Linked:
    """Symbols and initialized memory of an executable."""

    def __init__(self, path, prefix):
        self.data = path.read_bytes()
        self.symbols = {}
        for line in output(tool("LLVM_NM", "llvm-nm"), "--defined-only", path).splitlines():
            address, _, *name = line.split()
            if name:  # newer LLVM also lists unnamed mapping symbols
                self.symbols[name[0].removeprefix(prefix)] = int(address, 16)
        reader = {b"\x7fE": self.elf, b"MZ": self.pe}.get(self.data[:2], self.macho)
        self.ranges = list(reader())

    def elf(self):
        start = struct.unpack_from("<Q", self.data, 32)[0]
        stride, count = struct.unpack_from("<HH", self.data, 54)
        for i in range(count):
            kind, _, offset, address, _, size, memory = struct.unpack_from("<IIQQQQQ", self.data, start + i * stride)
            if kind == 1:
                yield address, offset, size, memory

    def macho(self):
        at = 32
        for _ in range(struct.unpack_from("<I", self.data, 16)[0]):
            kind, size = struct.unpack_from("<II", self.data, at)
            if kind == 0x19:
                address, memory, offset, file = struct.unpack_from("<QQQQ", self.data, at + 24)
                if address:
                    yield address, offset, file, memory
            at += size

    def pe(self):
        at = struct.unpack_from("<I", self.data, 60)[0]
        count, optional = struct.unpack_from("<H", self.data, at + 6)[0], struct.unpack_from("<H", self.data, at + 20)[0]
        base = struct.unpack_from("<Q", self.data, at + 48)[0]
        self.base = base
        for i in range(count):
            name, memory, address, size, offset = struct.unpack_from("<8sIIII", self.data, at + 24 + optional + 40 * i)
            yield base + address, offset, min(size, memory), memory
            if name.rstrip(b"\0") == b".pdata":
                self.pdata = self.data[offset:offset + memory]

    def read(self, address, size):
        for start, offset, length, _ in self.ranges:
            if start <= address and address + size <= start + length:
                at = offset + address - start
                return self.data[at:at + size]
        raise ValueError(f"{address:#x} is not in the file")

    def cpu(self, isa):
        """Map the image with a stack and a return address."""
        arch, mode, sp, result, link = CPUS[isa]
        cpu = u.Uc(arch, mode)
        pages = {page for start, _, _, memory in self.ranges
                 for page in range(start >> 12, (start + memory + 4095) >> 12)}
        for page in sorted(pages):
            cpu.mem_map(page << 12, 4096)
        for start, offset, length, _ in self.ranges:
            cpu.mem_write(start, self.data[offset:offset + length])
        cpu.mem_map(0, 0x10000)
        cpu.reg_write(sp, TOP)
        if link is None:
            cpu.mem_write(TOP, struct.pack("<Q", STOP))
        else:
            cpu.reg_write(link, STOP)
        return cpu, result


def emit(platform, mode, count, path):
    with path.open("wb") as file:
        subprocess.run(["target/object-limits", platform.target, mode, str(count)], stdout=file, check=True)
    return path


def external(platform, work):
    """An object that owns the entry point and the external symbol."""
    prefix = "_" if platform.linker == "macho" else ""
    source = work / f"{platform.target}-outside.s"
    source.write_text(f""".globl {prefix}start, {prefix}outside
.text
{prefix}start: nop
.data
.p2align 4
.skip 48
{prefix}outside: .quad 0
""")
    path = source.with_suffix(".o")
    subprocess.run(["clang", f"--target={platform.triple}", "-c", source, "-o", path], check=True)
    return path


def link(platform, objects, path, *flags):
    if platform.linker == "elf":
        command = [tool("LD_LLD", "ld.lld"), "-static", "--no-relax", "-e", "start", *flags, *objects, "-o", path]
    elif platform.linker == "macho":
        command = [tool("LD64_LLD", "ld64.lld"), "-arch", platform.isa, "-platform_version", "macos",
                   "11.0", "11.0", "-e", "_start", *objects, "-o", path]
    else:
        command = [tool("LLD_LINK", "lld-link"), "/machine:x64", "/nodefaultlib", "/entry:start", "/debug:symtab",
                   "/subsystem:console", "/opt:noref", "/opt:noicf", f"/out:{path}", *objects]
    return subprocess.run([*map(str, command)], capture_output=True, text=True)


def linked(platform, objects, path, *flags):
    done = link(platform, objects, path, *flags)
    assert done.returncode == 0, done.stderr
    return Linked(path, "_" if platform.linker == "macho" else "")


def call_target(isa, code, at):
    if isa == "x86_64":
        assert code[0] == 0xe8
        return at + 5 + struct.unpack_from("<i", code, 1)[0]
    if isa == "arm64":
        word = struct.unpack("<I", code)[0]
        assert word >> 26 == 0x25
        return at + ((word & 0x3ffffff ^ 0x2000000) - 0x2000000) * 4
    high, low = struct.unpack("<iI", code)
    assert high & 0xfff == 0x97 and low & 0xfffff == 0x080e7
    return at + (high & ~0xfff) + (low >> 20 ^ 0x800) - 0x800


def check_pointers(platform, work, outside):
    image = linked(platform, [emit(platform, "pointers", 0, work / "pointers.o"), outside], work / "pointers")
    names = "constant", "writable", "zero", "function", "outside"
    at = image.symbols["links"]
    for name in names:
        for addend in ADDENDS:
            value = struct.unpack("<Q", image.read(at, 8))[0]
            assert value == (image.symbols[name] + addend) & WORD, f"{name}{addend:+#x} is {value:#x}"
            at += 8
        cpu, result = image.cpu(platform.isa)
        cpu.emu_start(image.symbols[f"get_{name}"], STOP, count=100)
        assert cpu.reg_read(result) == image.symbols[name], f"address of {name}"


def check_sites(platform, work, outside, count):
    image = linked(platform, [emit(platform, "sites", count, work / f"sites{count}.o"), outside],
                   work / f"sites{count}")
    wanted = image.symbols["function"], image.symbols["outside"]
    size = {"x86_64": 5, "arm64": 4, "riscv64": 8}[platform.isa]
    at = image.symbols["calls"]
    code = image.read(at, count * size)
    values = struct.unpack(f"<{count}Q", image.read(image.symbols["links"], count * 8))
    for i in range(count):
        target = call_target(platform.isa, code[i * size:i * size + size], at + i * size)
        assert target == wanted[i % 2], f"call {i} of {count}"
        assert values[i] == wanted[i % 2] + i, f"pointer {i} of {count}"


def check_functions(platform, work, outside, count):
    """Every function keeps its own symbol, body and unwind entry."""
    image = linked(platform, [emit(platform, "functions", count, work / f"functions{count}.o"), outside],
                   work / f"functions{count}")
    starts = [image.symbols[f"f{i}"] for i in range(count)]
    assert starts == sorted(set(starts))
    if platform.linker == "coff":
        rows = list(struct.iter_unpack("<III", image.pdata))
        assert len(rows) == count
        for start, (begin, end, unwind) in zip(starts, rows):
            assert image.base + begin == start and begin < end <= begin + 32
            assert image.read(image.base + unwind, 4) == b"\x01\x04\x02\x05"
    for i in (0, 1, count // 2, count - 2, count - 1):
        cpu, result = image.cpu(platform.isa)
        cpu.emu_start(starts[i], STOP, count=100)
        assert cpu.reg_read(result) == i, f"function {i} of {count}"


def check_lines(platform, work, count):
    path = emit(platform, "lines", count, work / f"lines{count}.o")
    text = output(tool("LLVM_READOBJ", "llvm-readobj"), "--relocations", path)
    section = text[text.index(".debug$S"):]
    found = re.findall(r"0x([0-9A-F]+) IMAGE_REL_AMD64_(SECREL|SECTION) f(\d+)", section)
    assert [(kind, int(i)) for _, kind, i in found] == [
        (kind, i) for i in range(count) for kind in ("SECREL", "SECTION") * 2]


def check_reach(platform, work):
    """Resolve an external call at the last reachable address and one past it."""
    # Distances are measured from the address of the call instruction.
    size, low, high, step = {"x86_64": (5, 5 - (1 << 31), 5 + (1 << 31) - 1, 1),
                             "arm64": (4, -(1 << 27), (1 << 27) - 4, 4),
                             "riscv64": (8, -(1 << 31) - 2048, (1 << 31) - 2049, 1)}[platform.isa]
    path = emit(platform, "sites", 2, work / "reach.o")
    flags = "-e", "function", "-Ttext=0x90000000", "-Tdata=0xa0000000"
    first = linked(platform, [path], work / "reach", *flags, "--defsym=outside=0x90000000")
    at = first.symbols["calls"] + size  # the second call is external
    for distance, inside in ((low, True), (low - step, False), (high, True), (high + step, False)):
        address = at + distance
        done = link(platform, [path], work / "reach", *flags, f"--defsym=outside={address:#x}")
        if inside:
            assert done.returncode == 0, done.stderr
            image = Linked(work / "reach", "")
            assert image.symbols["calls"] == first.symbols["calls"]
            assert call_target(platform.isa, image.read(at, size), at) == address
        elif platform.isa == "arm64":
            # The linker inserts a veneer, so only the direct form is out of range.
            assert done.returncode == 0, done.stderr
            image = Linked(work / "reach", "")
            at = image.symbols["calls"] + size
            assert call_target(platform.isa, image.read(at, size), at) != address
        else:
            assert done.returncode != 0 and "out of range" in done.stderr, done.stderr


def check(job):
    platform, kind, count, work, outside = job
    if kind == "pointers":
        check_pointers(platform, work, outside)
    elif kind == "sites":
        check_sites(platform, work, outside, count)
    elif kind == "functions":
        check_functions(platform, work, outside, count)
    elif kind == "lines":
        check_lines(platform, work, count)
    else:
        check_reach(platform, work)


with tempfile.TemporaryDirectory(dir="target") as directory:
    jobs = []
    for platform in PLATFORMS:
        work = Path(directory) / platform.target
        work.mkdir()
        outside = external(platform, work)
        coff = platform.linker == "coff"
        jobs.append((platform, "pointers", 0, work, outside))
        jobs += [(platform, "sites", n, work, outside) for n in (SITES if coff else SITES[-1:])]
        jobs += [(platform, "functions", n, work, outside) for n in (FUNCTIONS if coff else FUNCTIONS[-1:])]
        if coff:
            jobs += [(platform, "lines", n, work, outside) for n in LINES]
        if platform.linker == "elf":
            jobs.append((platform, "reach", 0, work, outside))
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for job, pending in [(job, pool.submit(check, job)) for job in jobs]:
            try:
                pending.result()
            except Exception as error:
                raise RuntimeError(f"{job[0].target} {job[1]} {job[2]}") from error
print(f"{len(jobs)} ELF, Mach-O and COFF limit checks passed")
