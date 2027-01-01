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


def bits(word, high, low):
    return word >> low & (1 << high - low + 1) - 1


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
        return "i" if f3 == 0 else None  # FENCE, but not FENCE.I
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
        return {2: "f", 3: "d", 0: "v", 5: "v", 6: "v", 7: "v"}.get(f3)
    if major == 0x57:
        return "v"
    scale = {0: "f", 1: "d"}.get(f7 & 3)
    if major in (0x43, 0x47, 0x4b, 0x4f):
        return scale
    if major != 0x53 or not scale:
        return None
    kind = f7 >> 2
    known = (kind < 4 or kind == 4 and f3 < 3 or kind == 5 and f3 < 2
             or kind == 8 and rs2 == 1 - (f7 & 3)  # between F32 and F64
             or kind == 0x0b and rs2 == 0
             or kind == 0x14 and f3 < 3
             or kind in (0x18, 0x1a) and rs2 < 4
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
               0x40b57533: None,  # ANDN from Zbb
               0x60051513: None,  # CLZ from Zbb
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
