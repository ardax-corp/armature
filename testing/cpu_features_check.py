"""Encodings, instruction sets and ELF attributes of optional CPU features."""
from collections import defaultdict
from pathlib import Path
import re
import subprocess
import sys

from elf_functions import functions
import rv64_isa

WORK = Path(sys.argv[1])
MACHINES = {"x86_64": 62, "aarch64": 183, "riscv64": 243}
# Instructions that only each feature may introduce, as LLVM prints them.
OWN = {
    "popcnt": "popcntl popcntq",
    "lzcnt": "lzcntl lzcntq",
    "bmi1": "tzcntl tzcntq andnl andnq",
    "bmi2": "shlxl shlxq sarxl sarxq shrxl shrxq rorxl rorxq",
    "zba": "sh1add sh2add sh3add add.uw",
    "zbb": "andn min minu max maxu clz ctz cpop clzw ctzw cpopw rev8 "
           "rol ror rolw rorw rori roriw",
    "lse": "casal ldaddal swpal ldclral ldsetal ldeoral",
}
OWN = {name: set(text.split()) for name, text in OWN.items()}
# More that a baseline object must not contain, although no target emits them.
OTHER = {"x86_64": "blsrl blsrq blsil blsiq blsmskl blsmskq bextrl bextrq mulxl mulxq pextq pdepq "
                   "movbel movbeq crc32q adcxq adoxq",
         "riscv64": "orn xnor sext.b sext.h sext.w.b zext.h zext.w orc.b slli.uw "
                    "sh1add.uw sh2add.uw sh3add.uw",
         "aarch64": "cas casa casl casp ldadd ldadda ldaddl swp swpa swpl ldclr ldset ldeor "
                    "ldapr cntb addvl smax umax"}
CLANG = {"x86_64": ["--target=x86_64-linux-gnu", "-mpopcnt", "-mlzcnt", "-mbmi", "-mbmi2"],
         "aarch64": ["--target=aarch64-linux-gnu", "-march=armv8.1-a"],
         "riscv64": ["--target=riscv64-linux-gnu", "-march=rv64imfd_zba_zbb", "-mabi=lp64d",
                     "-mno-relax"]}


def emit(target, mode, prefix="f_"):
    return subprocess.check_output([WORK / "emit", target, mode, prefix])


def assemble(arch, source):
    path = WORK / f"{arch}-reference.o"
    subprocess.run(["clang", *CLANG[arch], "-x", "assembler", "-c", "-", "-o", path],
                   input=source, text=True, check=True)
    return functions(path, MACHINES[arch])


def function(name, lines):
    body = "\n".join(lines)
    return f".globl {name}\n.type {name},@function\n{name}:\n{body}\n.size {name},.-{name}\n"


def x86_lines():
    low = "ax cx dx bx sp bp si di".split()
    names = {False: [f"%e{r}" for r in low] + [f"%r{i}d" for i in range(8, 16)],
             True: [f"%r{r}" for r in low] + [f"%r{i}" for i in range(8, 16)]}
    for wide in (False, True):
        r, s, bits = names[wide], "lq"[wide], (32, 64)[wide]
        for d in range(16):
            for a in range(16):
                for op, prefix in (("popcnt", 0xb8), ("lzcnt", 0xbd), ("tzcnt", 0xbc)):
                    # The library always writes a REX prefix, which LLVM omits
                    # when it would be empty.
                    if not wide and d < 8 and a < 8:
                        yield f".byte 0xf3,0x40,0x0f,{prefix},{0xc0 | d << 3 | a}"
                    else:
                        yield f"{op}{s} {r[a]},{r[d]}"
                if d != a:
                    yield f"rorx{s} $7,{r[a]},{r[d]}"
                    yield f"rorx{s} ${bits - 7},{r[a]},{r[d]}"
                for b in (0, 1, 2, 5, 8, 11, 13, 15):
                    yield f"andn{s} {r[a]},{r[b]},{r[d]}"
                    if b != 1:
                        for op in ("shlx", "sarx", "shrx"):
                            yield f"{op}{s} {r[b]},{r[a]},{r[d]}"


def rv64_lines():
    regs = [f"x{i}" for i in (1, 5, 6, 9, 10, 15, 17, 24, 31)]
    for d in regs:
        for a in regs:
            for w, bits in (("w", 32), ("", 64)):
                for op in ("clz", "ctz", "cpop"):
                    yield f"{op}{w} {d},{a}"
                yield f"rev8 {d},{a}"
                if w:
                    yield f"srai {d},{d},32"
                yield f"rori{w} {d},{a},{bits - 5}"
                yield f"rori{w} {d},{a},5"
            for b in regs:
                for op in "rolw rol rorw ror andn min minu max maxu".split():
                    yield f"{op} {d},{a},{b}"


def check_encodings():
    for arch, lines in (("x86_64", x86_lines()), ("riscv64", rv64_lines())):
        lines = list(lines)
        want = assemble(arch, ".option norvc\n" * (arch == "riscv64") + function("all", lines))["all"]
        got = emit(arch, "encodings")
        if got != want:
            at = next((i for i, (x, y) in enumerate(zip(got, want)) if x != y), min(len(got), len(want)))
            raise SystemExit(f"{arch}: encodings differ from LLVM at byte {at} of {len(want)}")
        print(f"{arch}: {len(lines)} optional encodings match LLVM")
    # An A64 alias hides the operands, so spell every register.
    helpers = {"cas": ["casal x1,x2,[x0]", "mov x0,x1"],
               "add": ["ldaddal x1,x0,[x0]"], "swap": ["swpal x1,x0,[x0]"],
               "and": ["mvn x1,x1", "ldclral x1,x0,[x0]"],
               "or": ["ldsetal x1,x0,[x0]"], "xor": ["ldeoral x1,x0,[x0]"]}
    want = assemble("aarch64", "".join(function("f_" + n, [*b, "ret"]) for n, b in helpers.items()))
    path = WORK / "lse.o"
    path.write_bytes(emit("aarch64+lse", "atomics"))
    assert functions(path, 183) == want
    print("aarch64: 6 LSE helpers match LLVM")


def mnemonics(target, modes):
    """Every mnemonic in the objects for this target, and their code sizes."""
    arch, _, system = target.split("+")[0].partition("-")
    found, sizes = set(), defaultdict(int)
    options = ["-M", "no-aliases"] if arch == "riscv64" else []
    for mode in modes:
        path = WORK / f"{target}-{mode}.o"
        path.write_bytes(emit(target, mode))
        if arch == "riscv64":
            rv64_isa.check(path)
        attributes = {"x86_64": "+popcnt,+lzcnt,+bmi,+bmi2,+movbe,+crc32,+adx",
                      "aarch64": "+lse,+sve,+rcpc,+cssc",
                      "riscv64": "+m,+f,+d,+v,+zba,+zbb"}[arch]
        text = subprocess.check_output(["llvm-objdump", "-d", *options,
                                        f"--mattr={attributes}", path], text=True)
        rows = re.findall(r"^\s*[0-9a-f]+:((?: [0-9a-f]+)+)\s+(\S+)", text, re.M)
        assert rows
        # Zero bytes pad the gaps between functions.
        assert all(name != "<unknown>" or not int(raw.replace(" ", ""), 16) for raw, name in rows), target
        found |= {name for _, name in rows}
        if not system:
            for name, code in functions(path, MACHINES[arch]).items():
                sizes[name] += len(code)
    return found, sizes


def check_sets():
    groups = {"x86_64": ["popcnt", "lzcnt", "bmi1", "bmi2"], "riscv64": ["zba", "zbb"], "aarch64": ["lse"]}
    for arch, features in groups.items():
        modes = ["functions", "loops"] + ["atomics"] * (arch == "aarch64")
        optional = set.union(*(OWN[f] for f in features))
        everything = optional | set(OTHER[arch].split())
        for target in (arch, arch + "+v") if arch == "riscv64" else (arch,):
            plain, _ = mnemonics(target, modes)
            assert not plain & everything, (target, plain & everything)
        for feature in features:
            found, _ = mnemonics(f"{arch}+{feature}", modes)
            assert found & everything == OWN[feature], (feature, found & everything ^ OWN[feature])
        found, _ = mnemonics("+".join([arch, *features]), modes)
        assert found & everything == optional, (arch, found & everything ^ optional)
        print(f"{arch}: baseline has no optional instruction, {', '.join(features)} add only their own")


def check_desktop():
    for target, features in (("x86_64-windows", ["popcnt", "lzcnt", "bmi1", "bmi2"]),
                             ("x86_64-macos", ["popcnt", "lzcnt", "bmi1", "bmi2"]),
                             ("aarch64-macos", ["lse"])):
        arch = target.split("-")[0]
        modes = ["functions", "loops"] + ["atomics"] * (arch == "aarch64")
        optional = set.union(*(OWN[f] for f in features))
        everything = optional | set(OTHER[arch].split())
        plain, _ = mnemonics(target, modes)
        assert not plain & everything, (target, plain & everything)
        for feature in features:
            found, _ = mnemonics(f"{target}+{feature}", modes)
            assert found & everything == OWN[feature], (target, feature, found & everything ^ OWN[feature])
        print(f"{target}: baseline has no optional instruction, {', '.join(features)} add only their own")


def check_attributes():
    for target, names in (("riscv64", ()), ("riscv64+zba", ("zba1p0",)), ("riscv64+zbb", ("zbb1p0",)),
                          ("riscv64+v+zba+zbb", ("v1p0", "zba1p0", "zbb1p0"))):
        path = WORK / "attributes.o"
        path.write_bytes(emit(target, "functions"))
        text = subprocess.check_output(["readelf", "-A", path], text=True)
        isa = re.search(r'Tag_RISCV_arch: "([^"]+)"', text)[1].split("_")
        assert {n for n in isa if n.startswith(("zba", "zbb")) or n == "v1p0"} == set(names), isa
    print("riscv64: ELF attributes name the selected extensions")


if __name__ == "__main__":
    check_encodings()
    check_sets()
    check_desktop()
    check_attributes()
