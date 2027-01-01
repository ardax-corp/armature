"""Inputs and expected results for testing/cost_cases.coil, computed without Armature.

Each function takes the 4 KiB buffer and the count passed to `run`, updates
the buffer like the generated program and returns the unsigned I64 result.
"""
import random
import struct

LIMIT = 4096
MASK = (1 << 64) - 1


def signed(n):
    n &= MASK
    return n - (1 << 64) if n >> 63 else n


def single(x):
    # Rounding an F64 sum or product of two F32 values gives the F32 result.
    return struct.unpack("<f", struct.pack("<f", x))[0]


def words(data, count, offset=0):
    return list(struct.unpack_from(f"<{count}Q", data, offset))


def initial(case):
    rng = random.Random("armature " + case)
    if case == "arrays":
        floats = [rng.randrange(-64, 64) / 8 for _ in range(512)]
        return bytearray(struct.pack("<512f", *floats).ljust(LIMIT, b"\0"))
    if case == "tagged":
        records = [(i * 7 % 5 % 4, signed(rng.getrandbits(64)) >> 20) for i in range(256)]
        return bytearray(b"".join(struct.pack("<qq", *record) for record in records))
    if case == "tuples":
        # Small enough to convert to F64 exactly.
        return bytearray(struct.pack("<512q", *(rng.randrange(1 << 40) for _ in range(512))))
    return bytearray(rng.randbytes(LIMIT))


def arrays(data, n):
    left = struct.unpack_from(f"<{n}f", data)
    right = struct.unpack_from(f"<{n}f", data, 1024)
    out = [single(single(x * y) + x) for x, y in zip(left, right)]
    struct.pack_into(f"<{n}f", data, 2048, *out)
    total = 1.0
    for x, y in zip(reversed(out), reversed(right)):
        total = single(total + single(x * y))
    result = struct.unpack("<I", struct.pack("<f", total))[0]
    for word in words(data, n // 2, 2048):
        result ^= word
    return result


def tuples(data, n):
    a, b, x, y = words(data, 4)
    x, y = float(x), float(y)
    for _ in range(n):
        a, b = (a * 3 + b) & MASK, a ^ b >> 7
        x, y = x * 0.5 + y, y * 0.5 - x
    bits = struct.unpack("<QQ", struct.pack("<dd", x, y))
    return ((a ^ b) + sum(bits)) & MASK


def tagged(data, n):
    acc = 7
    for i in range(n):
        tag, payload = struct.unpack_from("<qq", data, i * 16)
        if tag == 0:
            acc += payload
        elif tag == 1:
            acc = (acc ^ payload) * 31
        elif tag == 2:
            quotient = abs(payload) // 10 * (-1 if payload < 0 else 1)
            acc += payload - quotient * 10 - quotient
        else:
            acc ^= payload + tag
        acc = signed(acc)
    return acc & MASK


def tiny(data, n):
    x = words(data, 1)[0]
    for _ in range(n):
        for k in range(48):
            m = k * 5 + 3
            x = [x + m, x ^ m, x * m, (x >> 1) + m][k % 4] & MASK
    return x


def large(data, n):
    x, y = words(data, 2)
    for _ in range(n):
        for k in range(160):
            if k % 8 == 7 or x < y:
                again = (x + k + 1) & MASK
                x, y = again ^ y, again
            else:
                x, y = y * (k + 3) & MASK, x
    return x ^ y


def pressure(data, n):
    row = words(data, 24)
    for count in range(n, 0, -1):
        row = [(value + (row[(j + 1) % 24] ^ count)) & MASK for j, value in enumerate(row)]
    result = row[0]
    for value in row[1:]:
        result = result * 31 & MASK ^ value
    return result


def calls(data, n):
    values = [(word + j) & MASK for j, word in enumerate(words(data, 12))]
    acc = 1
    for count in range(n, 0, -1):
        for value in values:
            acc = (acc * 31 + value & MASK) ^ count
    return acc


def recursion(data, n):
    results = [1, 1]
    for word in words(data, n + 1)[2:]:
        results.append(results[-1] + results[-2] + word & MASK)
    return results[n]


def locals(data, n):  # noqa: A001
    fields = [0, 8, 16, 24]
    for word in words(data, n):
        fields[0] = (fields[0] + word) & MASK
        fields[1] ^= word * 3 & MASK
        if signed(word) > signed(fields[2]):
            fields[2] = word
        fields[3] = (fields[3] + fields[2]) & MASK
    result = fields[0]
    for value in fields[1:]:
        result = result * 31 & MASK ^ value
    return result


# Function, emulated count and native count.
CASES = {
    "arrays": (arrays, 24, 256),
    "tuples": (tuples, 8, 200),
    "tagged": (tagged, 20, 256),
    "tiny": (tiny, 2, 40),
    "large": (large, 2, 20),
    "pressure": (pressure, 8, 200),
    "calls": (calls, 4, 50),
    "recursion": (recursion, 9, 18),
    "locals": (locals, 16, 512),
}
