"""Check the unwind records and termination handlers of Windows objects."""
from pathlib import Path
from struct import unpack_from
import sys

HANDLER = "__C_specific_handler"
RVA, REL32 = 3, 4


def load(data):
    machine, count, _, at, total, _, _ = unpack_from("<2H3I2H", data)
    assert machine == 0x8664
    strings = at + 18 * total

    def text(raw):
        zero, offset = unpack_from("<2I", raw)
        if zero:
            return raw.rstrip(b"\0").decode()
        end = data.index(b"\0", strings + offset)
        return data[strings + offset:end].decode()

    symbols, skip = [], 0
    for i in range(total):
        raw = data[at + 18 * i:at + 18 * i + 18]
        value, section, kind, _, extra = unpack_from("<IhH2B", raw, 8)
        symbols.append(None if skip else (text(raw[:8]), value, section))
        skip = skip - 1 if skip else extra
    sections = {}
    for i in range(count):
        raw = data[20 + 40 * i:60 + 40 * i]
        size, offset, fixes, _, number = unpack_from("<4IH", raw, 16)
        name = raw[:8].rstrip(b"\0").decode()
        relocs = {}
        for j in range(number):
            place, symbol, kind = unpack_from("<2IH", data, fixes + 10 * j)
            relocs[place] = (kind, symbols[symbol])
        sections[name] = (i + 1, data[offset:offset + size], relocs)
    return sections, symbols


def check(path):
    sections, symbols = load(Path(path).read_bytes())
    number, code, calls = sections[".text"]
    _, info, info_fixes = sections[".xdata"]
    _, rows, row_fixes = sections[".pdata"]
    functions = {s[1]: s[0] for s in symbols if s and s[2] == number and not s[0].startswith(".")}

    def address(data, fixes, at):
        """The symbol and the section offset that one field holds."""
        kind, (name, value, section) = fixes[at]
        assert kind == RVA
        return name, section, value + unpack_from("<I", data, at)[0]

    def released(start, end):
        return [s[0] for at, (kind, s) in sorted(calls.items())
                if start <= at < end and kind == REL32 and code[at - 1] == 0xE8]

    last = guards = handlers = 0
    pending = set()
    for at in range(0, len(rows), 12):
        _, section, start = address(rows, row_fixes, at)
        assert section == number
        _, _, end = address(rows, row_fixes, at + 4)
        _, _, record = address(rows, row_fixes, at + 8)
        assert last <= start < end <= len(code)
        last = end
        # RBP is the frame pointer. Saved registers add to the unwind codes.
        flags, _, count, frame = info[record:record + 4]
        assert flags in (1, 0x11) and frame == 5
        tail = record + 4 + 2 * (count + count % 2)
        if flags == 1:
            if start not in functions:
                # A handler: a frame, the releases in order, then a return.
                assert start in pending, hex(start)
                pending.discard(start)
                assert released(start, end) and code[end - 1] == 0xC3
                handlers += 1
            continue
        assert start in functions and not pending
        guards += 1
        assert address(info, info_fixes, tail)[0] == HANDLER
        before = start
        for i in range(unpack_from("<I", info, tail + 4)[0]):
            fields = tail + 8 + 16 * i
            _, _, first = address(info, info_fixes, fields)
            _, _, limit = address(info, info_fixes, fields + 4)
            _, _, handler = address(info, info_fixes, fields + 8)
            assert unpack_from("<I", info, fields + 12)[0] == 0
            assert before <= first < limit < end <= handler
            before = limit
            pending.add(handler)
            # The range ends behind a NOP, so it holds the return address.
            assert code[limit - 1] == 0x90
            direct = limit - 5 in calls and code[limit - 6] == 0xE8
            indirect = code[limit - 3] == 0xFF and code[limit - 2] & 0xF8 == 0xD0
            assert direct or indirect, hex(limit)
    assert not pending and guards and handlers
    print(f"{path}: {guards} functions with {handlers} termination handlers")


for item in sys.argv[1:]:
    check(item)
