"""Check compact unwind records and landing pads in a Darwin object."""
from pathlib import Path
import struct
import sys

UNSIGNED, X86_BRANCH, ARM_BRANCH = 0, 2, 2
RESUME, PERSONALITY = "__Unwind_Resume", "___gcc_personality_v0"


def load(data):
    magic, cpu, _, kind, count, _ = struct.unpack_from("<6I", data)
    assert (magic, kind) == (0xFEEDFACF, 1)
    sections, symbols, pos = {}, [], 32
    for _ in range(count):
        tag, length = struct.unpack_from("<2I", data, pos)
        if tag == 0x19:
            for i in range(struct.unpack_from("<I", data, pos + 64)[0]):
                at = pos + 72 + 80 * i
                name = data[at:at + 16].rstrip(b"\0").decode()
                sections[name] = (i + 1, *struct.unpack_from("<2Q5I", data, at + 32))
        elif tag == 2:
            at, total, strings, _ = struct.unpack_from("<4I", data, pos + 8)
            for i in range(total):
                index, flags, section, _, value = struct.unpack_from("<I2BHQ", data, at + 16 * i)
                name = data[strings + index:].split(b"\0", 1)[0].decode()
                symbols.append((name, flags, section, value))
        pos += length
    return cpu == 0x100000C, sections, symbols


def relocations(data, section, symbols):
    _, _, _, _, _, at, count, _ = section
    out = {}
    last = 1 << 32
    for i in range(count):
        place, bits = struct.unpack_from("<2I", data, at + 8 * i)
        assert place < last, "relocations must descend"
        last = place
        extern, kind = bits >> 27 & 1, bits >> 28
        target = symbols[bits & 0xFFFFFF][0] if extern else bits & 0xFFFFFF
        out[place] = (kind, target)
    return out


def uleb(data, at):
    value = shift = 0
    while True:
        byte = data[at]
        value |= (byte & 127) << shift
        at, shift = at + 1, shift + 7
        if byte < 128:
            return value, at


def saves(code, arm):
    """The low bits of the record, from the stores at the start of the code."""
    bits = words = at = 0
    while arm:
        word, at = int.from_bytes(code[at:at + 4], "little"), at + 4
        if word & 0xFF0003E0 == 0xD10003E0 or at <= 8:
            continue  # SUB SP, and the frame record
        kind = {0xA9000000: (19, 0), 0x6D000000: (8, 8)}.get(word & 0xFFC00000)
        low, high, offset = word & 31, word >> 10 & 31, (word >> 15 & 127) - 128
        # STP of a pair at the next lower address below X29.
        if not kind or word >> 5 & 31 != 29 or offset != -words - 2 or low != high + 1:
            return bits
        words += 2
        bits |= 1 << (high - kind[0]) // 2 + kind[1]
    # MOV [RSP + d], reg for each register in ascending slots, below RBP.
    numbers = {3: 1, 12: 2, 13: 3, 14: 4, 15: 5}
    at, size = 4, 0
    if code[at:at + 3] in (b"\x48\x83\xec", b"\x48\x81\xec"):
        wide = code[at + 1] == 0x81
        size = int.from_bytes(code[at + 3:at + (7 if wide else 4)], "little")
        at += 7 if wide else 4
    first = count = 0
    while code[at] in (0x48, 0x4C) and code[at + 1] == 0x89 and code[at + 2] & 7 == 4 and code[at + 3] == 0x24:
        reg = code[at + 2] >> 3 & 7 | (8 if code[at] == 0x4C else 0)
        mode = code[at + 2] >> 6
        place = int.from_bytes(code[at + 4:at + 4 + (0, 1, 4)[mode]], "little")
        if reg not in numbers or count and place != first + 8 * count:
            break
        first = first if count else place
        bits |= numbers[reg] << 3 * count
        count, at = count + 1, at + 4 + (0, 1, 4)[mode]
    return bits | (size - first) // 8 << 16 if count else 0


def check(path):
    data = Path(path).read_bytes()
    arm, sections, symbols = load(data)
    text = sections["__text"]
    functions = {value: name for name, flags, section, value in symbols if flags == 15 and section == 1}
    tables = {name: value for name, flags, section, value in symbols if flags == 31}
    number, address, size, offset, *_ = sections["__gcc_except_tab"]
    assert all(section == number for _, flags, section, _ in symbols if flags == 31)
    calls = {place + 4: name for place, (kind, name) in relocations(data, text, symbols).items()
             if kind == (ARM_BRANCH if arm else X86_BRANCH)}
    records = sections["__compact_unwind"]
    fixes = relocations(data, records, symbols)
    assert records[2] == 32 * len(functions)
    seen = 0
    for i in range(len(functions)):
        start, length, mode, personality, table = struct.unpack_from("<Q2I2Q", data, records[3] + 32 * i)
        assert fixes[32 * i] == (UNSIGNED, 1) and personality == table == 0
        name = functions[start]
        frame = 0x04000000 if arm else 0x01000000
        frame |= saves(data[text[3] + start:text[3] + start + length], arm)
        if mode == frame:
            assert 32 * i + 16 not in fixes and 32 * i + 24 not in fixes
            continue
        seen += 1
        assert mode == frame | 0x40000000, (name, hex(mode), hex(frame))
        assert fixes[32 * i + 16] == (UNSIGNED, PERSONALITY)
        assert fixes[32 * i + 24] == (UNSIGNED, "_GCC_except_table." + name[1:])
        at = offset + tables["_GCC_except_table." + name[1:]] - address
        assert data[at:at + 3] == bytes([255, 255, 1]), name
        span, at = uleb(data, at + 3)
        end, last, pads = at + span, 0, []
        while at < end:
            fields = []
            for _ in range(4):
                value, at = uleb(data, at)
                fields.append(value)
            first, count, pad, action = fields
            assert last <= first and action == 0 and count > 0
            last = first + count
            assert last < pad < length, name
            pads.append(pad)
            # The protected range ends at the return address of a call.
            if start + last not in calls:
                code = data[text[3] + start + first:text[3] + start + last]
                if arm:
                    assert int.from_bytes(code[-4:], "little") & ~0x3E0 == 0xD63F0000, name  # BLR
                else:
                    assert code[-2] == 0xFF and code[-1] & 0xF8 == 0xD0, name  # CALL reg
        assert at == end <= offset + size and pads
        # Each landing pad ends in a call that resumes unwinding. A pad without
        # calls only moves its owners and continues in the last one.
        for pad, limit in zip(sorted(pads), sorted(pads)[1:] + [length]):
            inside = [calls[at] for at in sorted(calls) if start + pad < at <= start + limit]
            if not inside and limit < length:
                continue
            assert len(inside) > 1 and inside[-1] == RESUME and RESUME not in inside[:-1], (name, inside)
    assert seen == len(tables) > 0
    print(f"{path}: {seen} functions with landing pads")


if __name__ == "__main__":
    for item in sys.argv[1:]:
        check(item)
