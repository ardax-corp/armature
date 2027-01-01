"""Compare the instructions in RV64 objects with the features they declare.

The classifier accepts only encodings of the scalar base and the listed
extensions. Anything else, compressed code included, is an error.
"""
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from elf_functions import functions

BASE = {"i", "m", "f", "d", "zicsr"}


def codes(*groups):
    """Expand (first, last) ranges and single numbers."""
    return {n for g in groups for n in (range(g[0], g[1] + 1) if isinstance(g, tuple) else (g,))}


# The six-bit operations of V 1.0 by operand form, indexed by funct3. Later
# extensions such as Zvbb use the gaps. Forms with fixed fields are below.
VECTOR = {
    0: codes(0, 2, (4, 7), (9, 12), 14, 17, 19, (24, 29), (32, 35), 37, 39, (40, 49)),
    3: codes(0, 3, (9, 12), 14, 15, 17, 24, 25, (28, 31), 32, 33, 37, (40, 47)),
    4: codes(0, (2, 7), (9, 12), 14, 15, 17, 19, (24, 31), (32, 35), 37, 39, (40, 47)),
    2: codes((0, 11), (32, 39), 41, 43, 45, 47, (48, 56), (58, 61), 63),
    6: codes((8, 11), 14, 15, (32, 39), 41, 43, 45, 47, (48, 56), (58, 63)),
    1: codes((0, 10), 24, 25, 27, 28, 32, 36, (40, 52), 54, 56, (60, 63)),
    5: codes(0, 2, 4, 6, (8, 10), 14, 15, 24, 25, (27, 29), 31, 32, 33, 36, 39, (40, 48), 50, 52, 54, 56,
             (60, 63)),
}


def vector(word):
    """Whether an OP-V word is defined by V 1.0."""
    f3, op, plain = bits(word, 14, 12), word >> 26, word >> 25 & 1
    rs1, rs2 = bits(word, 19, 15), bits(word, 24, 20)
    if f3 == 7:  # VSETVLI, VSETIVLI and VSETVL, without reserved VTYPE bits
        return bits(word, 30, 28) == 0 if word >> 31 == 0 else \
            bits(word, 29, 28) == 0 if word >> 30 == 3 else word >> 25 == 0x40
    if f3 in (0, 3, 4):
        if op == 16 or op == 18 and f3 != 3:
            return not plain  # add and subtract with carry
        if op == 23:
            return not plain or rs2 == 0  # merge, or move with no second source
        if op == 39 and f3 == 3:
            # Whole register moves name aligned groups.
            return plain and rs1 in (0, 1, 3, 7) and not (rs2 | bits(word, 11, 7)) & rs1
    elif op == 16:  # moves between scalars and element zero, mask counts
        if f3 in (5, 6):
            return plain and rs2 == 0
        return plain and rs1 == 0 or f3 == 2 and rs1 in (16, 17)
    elif op == 18 and f3 in (1, 2):  # conversions, integer extensions
        return rs1 in (codes((0, 3), (6, 12), (14, 23)) if f3 == 1 else codes((2, 7)))
    elif op == 19 and f3 == 1:  # square root, estimates, classification
        return rs1 in (0, 4, 5, 16)
    elif op == 20 and f3 == 2:  # mask prefixes, VIOTA and VID
        return rs1 in (1, 2, 3, 16) or rs1 == 17 and rs2 == 0
    elif op == 23:  # VCOMPRESS, floating merge and move
        return f3 == 2 and plain or f3 == 5 and (not plain or rs2 == 0)
    elif f3 == 2 and 24 <= op < 32:
        return plain  # mask logic
    return op in VECTOR[f3]


def vector_memory(word, store):
    f3, rs2, fields, plain = bits(word, 14, 12), bits(word, 24, 20), word >> 29, word >> 25 & 1
    if word >> 28 & 1:
        return False  # elements wider than 64 bits
    if bits(word, 27, 26):
        return True  # strided and indexed
    if rs2 == 8:  # whole registers
        return plain and fields in (0, 1, 3, 7) and (not store or f3 == 0) and not bits(word, 11, 7) & fields
    if rs2 == 11:  # masks
        return plain and fields == 0 and f3 == 0
    return rs2 == 0 or rs2 == 16 and not store


def bits(word, high, low):
    return word >> low & (1 << high - low + 1) - 1


def zbb(word):
    major, f3, f7, rs2 = word & 127, bits(word, 14, 12), word >> 25, bits(word, 24, 20)
    if major == 0x13:
        return (f7 == 0x30 and f3 == 1 and rs2 in (0, 1, 2, 4, 5)  # CLZ, CTZ, CPOP, SEXT.B, SEXT.H
                or f3 == 5 and (f7 >> 1 == 0x18 or word >> 20 in (0x287, 0x6b8)))  # RORI, ORC.B, REV8
    if major == 0x1b:
        return f7 == 0x30 and (f3 == 1 and rs2 < 3 or f3 == 5)
    if major == 0x33:
        return (f7 == 0x20 and f3 in (4, 6, 7)  # XNOR, ORN, ANDN
                or f7 == 5 and f3 > 3 or f7 == 0x30 and f3 in (1, 5))  # minimum, maximum, rotate
    return major == 0x3b and (f7 == 0x30 and f3 in (1, 5) or (f7, f3, rs2) == (4, 4, 0))  # ROLW, RORW, ZEXT.H


def extension(word):
    """Name the extension that defines a 32-bit instruction, or None."""
    major, f3, f7, rs2 = word & 127, bits(word, 14, 12), word >> 25, bits(word, 24, 20)
    if major in (0x17, 0x37, 0x6f):  # AUIPC, LUI, JAL
        return "i"
    if major == 0x67:
        return "i" if f3 == 0 else None
    if major == 0x63:
        return "i" if f3 not in (2, 3) else None
    if major == 0x03:
        return "i" if f3 != 7 else None
    if major == 0x23:
        return "i" if f3 < 4 else None
    if major == 0x0f:
        return "i" if word & 0xfffff == 0xf and word >> 28 in (0, 8) else None  # not FENCE.I
    if zbb(word):
        return "zbb"
    if major == 0x13:
        if f3 not in (1, 5):
            return "i"
        return "i" if f7 >> 1 == 0 or f3 == 5 and f7 >> 1 == 0x10 else None
    if major == 0x1b:
        if f3 == 1 and f7 >> 1 == 2:
            return "zba"  # SLLI.UW
        if f3 == 0 or f3 in (1, 5) and f7 == 0 or f3 == 5 and f7 == 0x20:
            return "i"
        return None
    if major in (0x33, 0x3b):
        wide = major == 0x33
        if f7 == 1:
            return "m" if wide or f3 in (0, 4, 5, 6, 7) else None
        if f7 == 0x10 and f3 in (2, 4, 6) or not wide and (f7, f3) == (4, 0):
            return "zba"  # SHnADD, SHnADD.UW and ADD.UW
        if f7 == 0 and (wide or f3 in (0, 1, 5)) or f7 == 0x20 and f3 in (0, 5):
            return "i"
        return None
    if major == 0x73:
        if f3 == 0:
            return "i" if word in (0x73, 0x100073) else None
        return "zicsr" if f3 != 4 else None
    if major == 0x2f:
        operations = (0, 1, 2, 3, 4, 8, 12, 16, 20, 24, 28)
        known = f3 in (2, 3) and f7 >> 2 in operations and (f7 >> 2 != 2 or rs2 == 0)
        return "a" if known else None
    if major in (0x07, 0x27):
        if f3 in (0, 5, 6, 7):
            return "v" if vector_memory(word, major == 0x27) else None
        return {2: "f", 3: "d"}.get(f3)
    if major == 0x57:
        return "v" if vector(word) else None
    scale = {0: "f", 1: "d"}.get(f7 & 3)
    if major in (0x43, 0x47, 0x4b, 0x4f):
        return scale if f3 not in (5, 6) else None  # reserved rounding modes
    if major != 0x53 or not scale:
        return None
    kind, rounded = f7 >> 2, f3 not in (5, 6)
    known = (kind < 4 and rounded or kind == 4 and f3 < 3 or kind == 5 and f3 < 2
             or kind == 8 and rounded and rs2 == 1 - (f7 & 3)  # between F32 and F64
             or kind == 0x0b and rounded and rs2 == 0
             or kind == 0x14 and f3 < 3
             or kind in (0x18, 0x1a) and rounded and rs2 < 4
             or kind == 0x1c and rs2 == 0 and f3 < 2
             or kind == 0x1e and rs2 == 0 and f3 == 0)
    return ("d" if kind == 8 else scale) if known else None


def declared(path):
    """ISA letters and multi-letter extensions in .riscv.attributes."""
    data = path.read_bytes()
    flags = struct.unpack_from("<I", data, 48)[0]
    assert flags == 4, f"{path} has ELF flags {flags:#x}"
    names = re.findall(rb"rv64[a-z0-9_]+", data)
    assert len(set(names)) == 1, f"{path} declares {names}"
    return {re.sub(r"\d+p\d+$", "", part) for part in names[0].decode().removeprefix("rv64").split("_")}


def check(path):
    """Return the extensions an object uses, all of which it must declare."""
    allowed, used = declared(path), {}
    for name, code in functions(path).items():
        assert len(code) % 4 == 0, f"{name} is not a whole number of words"
        for word in set(struct.unpack(f"<{len(code) // 4}I", code)):
            used.setdefault(word, name)
    found = set()
    for word, name in used.items():
        kind = extension(word)
        if kind not in allowed:
            raise AssertionError(f"{path}: {name} contains {word:#010x} ({kind or 'unknown'}), "
                                 f"which {'_'.join(sorted(allowed))} lacks")
        found.add(kind)
    return found


def main():
    # The classifier has to notice each extension before silence means much.
    samples = {0x00000013: "i", 0x02b50533: "m", 0x00b57553: "f", 0x02b57553: "d", 0x0eb5352f: "a",
               0x160532af: "a", 0x20a5efb3: "zba", 0x08b5053b: "zba", 0x0d0572d7: "v", 0x02056407: "v",
               0x262180d7: "v",  # VAND.VV
               0x062180d7: None,  # VANDN.VV from Zvbb
               0x40b57533: "zbb",  # ANDN
               0x60051513: "zbb",  # CLZ
               0x0ab55533: "zbb",  # MINU
               0x60b5053b: None,  # ROLW with a wrong funct3
               0x28b51533: None,  # BSET from Zbs
               0x0ab51533: None,  # CLMUL from Zbc
               0x0eb55533: None,  # CZERO.EQZ from Zicond
               0x04b57553: None,  # FADD.H from Zfh
               0x0000100f: None,  # FENCE.I
               0x00010001: None}  # two compressed NOPs
    for word, kind in samples.items():
        assert extension(word) == kind, f"{word:#010x} is {extension(word)}"
    with tempfile.TemporaryDirectory(dir="target") as directory:
        for suffix, extra in (("", set()), ("+a", {"a"}), ("+v", {"v"}), ("+zba", {"zba"})):
            path = Path(directory) / f"riscv64{suffix}.o"
            path.write_bytes(subprocess.check_output(["target/rv64-features", f"riscv64{suffix}"]))
            used = check(path)
            assert used - BASE == extra, f"{path.name} uses {used}"
            if not extra:
                assert declared(path) == BASE | {"zmmul"}, f"{path.name} declares {declared(path)}"
    print("RV64 baseline, A, V and Zba objects use only the instructions they declare")


if __name__ == "__main__":
    main()
