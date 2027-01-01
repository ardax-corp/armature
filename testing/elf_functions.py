"""Read the symbol bodies of little-endian ELF64 test objects."""
import struct
import subprocess


class Body(bytes):
    """Machine code that remembers its address in the object."""
    start = 0


def functions(path, machine=243):
    data = path.read_bytes()
    assert data[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<HH", data, 16) == (1, machine)
    headers, flags = struct.unpack_from("<QI", data, 40)
    if machine == 243:
        assert flags & 6 == 4  # ELF double-float ABI
    stride = struct.unpack_from("<H", data, 58)[0]
    table = subprocess.check_output(["readelf", "-Ws", path], text=True)
    symbols = {}
    for fields in map(str.split, table.splitlines()):
        if len(fields) == 8 and fields[3] == "FUNC" and fields[6] != "UND":
            section = headers + int(fields[6]) * stride
            start = struct.unpack_from("<Q", data, section + 24)[0] + int(fields[1], 16)
            body = Body(data[start:start + int(fields[2], 0)])  # hex from 100000
            body.start = int(fields[1], 16)
            symbols[fields[-1]] = body
    return symbols


# Compare mixed-bank and integer-only callback rows to their actual
# instruction encodings. Direct calls still use linker relocations.
def check_callbacks(machine, code, starts, pcs, sites):
    for line, name in sites:
        at = pcs[line] - starts[name]
        assert 0 <= at < len(code[name])
        insn = code[name][at:at + 4]
        if machine == 62:  # REX + CALL r64
            assert insn[0] in (0x40, 0x41) and insn[1] == 0xff and insn[2] & 0xf8 == 0xd0
        elif machine == 183:  # BLR Xn
            assert int.from_bytes(insn, "little") & 0xfffffc1f == 0xd63f0000
        else:  # JALR ra, 0(rs1)
            assert int.from_bytes(insn, "little") & 0xfff07fff == 0xe7
