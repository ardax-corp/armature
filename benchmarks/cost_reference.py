"""Inputs and expected results for testing/cost_cases.coil, computed without Armature.

Each function takes the 4 KiB buffer and the count passed to `run`, updates
the buffer like the generated program and returns the unsigned I64 result.
"""
import random
import re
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
    if case == "probe":
        # Fill 80 of 128 slots. Two in three lookups find their key.
        keys = [rng.getrandbits(64) | 1 for _ in range(80)]
        table = [0] * 256
        for key in keys:
            slot = hashed(key)
            while table[slot * 2]:
                slot = (slot + 1) % 128
            table[slot * 2:slot * 2 + 2] = key, rng.getrandbits(64)
        wanted = [rng.choice(keys) if rng.randrange(3) else rng.getrandbits(64) | 1 for _ in range(256)]
        return bytearray(struct.pack("<512Q", *table, *wanted))
    if case == "interpreter":
        code = bytes(byte & 255 for line in PROGRAM for byte in line)
        return bytearray(code.ljust(1024, b"\0") + rng.randbytes(LIMIT - 1024))
    if case == "parser":
        text = ""
        while len(text) < LIMIT:
            text += str(rng.randrange(-10**9, 10**9) >> rng.randrange(30)) + rng.choice((", ", ",\n", " "))
        return bytearray(text[:LIMIT].encode())
    if case == "matrix":
        values = [rng.randrange(-64, 64) / 8 for _ in range(288)]
        return bytearray(struct.pack("<288d", *values).ljust(LIMIT, b"\0"))
    if case == "search":
        text = bytes(rng.choices(b"abcd", (8, 1, 1, 1), k=3840))
        return bytearray(text + b"aabaac".ljust(248, b"\0") + struct.pack("<Q", 6))
    return bytearray(rng.randbytes(LIMIT))


def hashed(key):
    return (key * 0x9E3779B97F4A7C15 & MASK) >> 57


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


def large(data, n, diamonds=160):
    x, y = words(data, 2)
    for _ in range(n):
        for k in range(diamonds):
            if (k < 1000 if k % 8 == 7 else x < y):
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


def probe(data, n):
    table = words(data, 256)
    total = 0
    for key in words(data, n, 2048):
        slot = hashed(key)
        while table[slot * 2] not in (0, key):
            slot = (slot + 1) % 128
        total = (total * 31 + (table[slot * 2 + 1] if table[slot * 2] else 0)) & MASK
    return total


HALT, ADD, SUB, MUL, XOR, SHIFT, ADD_IMMEDIATE, JUMP_NONZERO, LOAD = range(9)
# Opcode, target register, source register, then a register or signed byte.
PROGRAM = (
    (LOAD, 2, 0, 0), (ADD, 1, 1, 2), (XOR, 3, 3, 1), (MUL, 4, 3, 5), (SHIFT, 6, 4, 17),
    (XOR, 1, 1, 6), (SUB, 7, 7, 3), (ADD_IMMEDIATE, 0, 0, -1), (JUMP_NONZERO, 0, 0, -8),
    (XOR, 1, 1, 7), (HALT, 1, 0, 0))


def interpreter(data, n):
    memory = words(data, 64, 1024)
    r = [n, *memory[1:8]]
    at = 0
    while True:
        code, target, x, y = PROGRAM[at]
        at += 1
        if code == HALT:
            return r[target]
        if code == JUMP_NONZERO:
            at += y - 1 if r[target] else 0
        else:
            r[target] = {ADD: lambda: r[x] + r[y], SUB: lambda: r[x] - r[y], MUL: lambda: r[x] * r[y],
                         XOR: lambda: r[x] ^ r[y], SHIFT: lambda: r[x] >> y,
                         ADD_IMMEDIATE: lambda: r[x] + y, LOAD: lambda: memory[r[x] % 64]}[code]() & MASK


def sort(data, n):
    ordered = sorted(map(signed, words(data, n)))
    struct.pack_into(f"<{n}q", data, 2048, *ordered)
    total = 0
    for value in ordered:
        total = (total * 31 + value) & MASK
    return total


def parser(data, n):
    total = 0
    for number in re.findall(rb"-\d*|\d+", data[:n]):
        total = (total * 31 & MASK) ^ (int(number.replace(b"-", b"-0")) & MASK)
    return total


def matrix(data, n):
    left, right = (struct.unpack_from(f"<{n * n}d", data, at) for at in (0, 1152))
    out = [float(sum(left[i * n + k] * right[k * n + j] for k in range(n)))
           for i in range(n) for j in range(n)]
    struct.pack_into(f"<{n * n}d", data, 2304, *out)
    total = 0
    for word in words(data, n * n, 2304):
        total = (total * 31 + word) & MASK
    return total


def search(data, n):
    total = 0
    for i in range(n - 5):
        if data[i:i + 6] == b"aabaac":
            total = (total * 31 + i) & MASK
    return total


def functions(size):
    def run(data, n):
        x, y = words(data, 2)
        for _ in range(n):
            for k in range(8):
                seed = k * size // 8
                left, right = x, y
                for i in range(8 + seed % 5):
                    if left < right:
                        left = (left * (seed + i + 3) & MASK) ^ right
                    else:
                        left, right = (right * (seed + i + 3) + left) & MASK, left
                x = (left + right + right) & MASK
        return x
    return run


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
    "probe": (probe, 32, 256),
    "interpreter": (interpreter, 8, 100),
    "sort": (sort, 24, 128),
    "parser": (parser, 96, 2048),
    "matrix": (matrix, 5, 12),
    "search": (search, 64, 2048),
}
# Larger inputs, used only for compile time and memory.
SCALE = {
    "functions64": (functions(64), 2, 20),
    "functions512": (functions(512), 2, 20),
    "functions4096": (functions(4096), 2, 20),
    "blocks5000": (lambda data, n: large(data, n, 1250), 2, 20),
}
# Compiling the others under Callgrind would take minutes.
COUNTED = ("functions64", "blocks5000")
