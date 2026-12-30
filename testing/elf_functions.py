"""Read the symbol bodies of little-endian ELF64 test objects."""
import struct
import subprocess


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
            symbols[fields[-1]] = data[start:start + int(fields[2])]
    return symbols
