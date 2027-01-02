"""Names, inputs and known answers of the kernels in testing/kernels.

The C form of a kernel in benchmarks/kernels gives the expected result. Some
kernels compute something that Python's library also has, which checks the C.
"""
import hashlib
import random
import struct
from typing import NamedTuple
import zlib

LIMIT = 32768
MASK = (1 << 64) - 1
FAMILIES = {
    "models": ("dot_f32", "axpy_f32", "matvec_f32", "matmul_f32", "rmsnorm_f32", "softmax_f32", "argmax_f32",
               "relu_f32", "dot_i8", "quantize_f32", "dequantize_i8", "table_rows_f32"),
    "bytes": ("sum_u8", "count_byte", "first_difference", "find_byte", "lower_case", "copy_u8", "zero_u8",
              "fill_u32", "utf8_sequences", "hex_decode", "sum_decimals"),
    "hashes": ("fnv1a", "rotate_mix", "xxhash32_lanes", "crc32_bits", "crc32_table", "adler32", "sha256_blocks",
               "chacha20_blocks"),
    "images": ("sad_u8", "blend_u8", "gray_u8", "stencil_f32", "blur_u8", "fir_f32", "saturating_add_u8",
               "clip_f32", "mix_i16", "max_i32", "power_f32"),
    "structures": ("hash_probe", "binary_search", "partition_i32", "heap_replace", "histogram_u8",
                   "prefix_sum_u32", "intersect_u64", "merge_i32", "filtered_sum", "list_sum"),
    "bits": ("popcount_loop", "popcount_masks", "leading_zeros_loop", "lowest_bit", "byte_swap_shifts",
             "rotate_shifts", "parity_folds", "bit_reverse_masks", "absolute_shifts", "morton_codes"),
}
FAMILY = {name: family for family, names in FAMILIES.items() for name in names}
KERNELS = tuple(FAMILY)
# Nobody designs an optimization against every fifth kernel. Their ratios show
# whether the gains on the others are general. Names stay here for good.
HELD_BACK = ("rmsnorm_f32", "quantize_f32", "first_difference", "fill_u32", "rotate_mix",
             "sha256_blocks", "stencil_f32", "mix_i16", "partition_i32", "merge_i32",
             "leading_zeros_loop", "bit_reverse_masks")
# 1,024 elements where nothing else is given.
COUNTS = {"matvec_f32": 64, "matmul_f32": 48, "table_rows_f32": 16, "hex_decode": 512, "xxhash32_lanes": 256,
          "crc32_bits": 256, "sha256_blocks": 4, "chacha20_blocks": 4, "fir_f32": 1016, "hash_probe": 512,
          "binary_search": 128, "heap_replace": 512, "intersect_u64": 512, "merge_i32": 512}

# Where a compiler may round differently when it may reorder float operations:
# the offset and number of F32 results in memory, or None for a returned F32.
ROUNDED = {"dot_f32": None, "axpy_f32": (8192, 1024), "matvec_f32": (20480, 64), "matmul_f32": (18432, 48 * 48),
           "rmsnorm_f32": (4096, 1024), "softmax_f32": (4096, 1024), "stencil_f32": (4096, 1024),
           "fir_f32": (8192, 1016), "power_f32": (8192, 1024)}


class Input(NamedTuple):
    data: bytes
    count: int


def place(*parts):
    """Lay out (offset, bytes) pairs in an otherwise empty buffer."""
    data = bytearray(LIMIT)
    for offset, part in parts:
        data[offset:offset + len(part)] = part
    assert len(data) == LIMIT
    return bytes(data)


def floats(rng, n, low=-4.0, high=4.0):
    return struct.pack(f"<{n}f", *(rng.uniform(low, high) for _ in range(n)))


def words(values, kind="I"):
    return struct.pack(f"<{len(values)}{kind}", *values)


def primes(n):
    found = []
    k = 2
    while len(found) < n:
        if all(k % p for p in found):
            found.append(k)
        k += 1
    return found


def root_bits(n, power):
    """The first 32 bits after the point of the square or cube root of n."""
    target = n << 32 * power
    low, high = 0, 1 << 40
    while high - low > 1:
        middle = (low + high) // 2
        low, high = (middle, high) if middle ** power <= target else (low, middle)
    return low & 0xffffffff


def message(rng, blocks):
    """A padded SHA-256 message, and the message itself."""
    text = rng.randbytes(blocks * 64 - 9)
    return text + b"\x80" + struct.pack(">Q", len(text) * 8), text


def text(rng, n, letters, weights=None):
    return bytes(rng.choices(letters, weights, k=n))


def utf8(rng, n):
    out = b""
    while len(out) < n:
        # Mostly ASCII in runs, with words in other scripts between them.
        low, high = rng.choice(((0x20, 0x7f), (0x20, 0x7f), (0x3b1, 0x3ca), (0x4e00, 0x9fff), (0x1f600, 0x1f640)))
        out += "".join(chr(rng.randrange(low, high)) for _ in range(rng.randrange(1, 12))).encode()
    return out[:n].decode(errors="ignore").encode().ljust(n, b".")


def hash_table(rng, keys):
    table = [0] * 2048
    for key in keys:
        slot = (key * 0x9e3779b1 & 0xffffffff) >> 22
        while table[slot * 2]:
            slot = (slot + 1) % 1024
        table[slot * 2:slot * 2 + 2] = key, rng.getrandbits(32)
    return table


def contents(name, rng, n):
    if name in ("dot_f32", "axpy_f32"):
        return place((0, floats(rng, n)), (4096, floats(rng, n)))
    if name == "matvec_f32":
        return place((0, floats(rng, n * n)), (16384, floats(rng, n)))
    if name == "matmul_f32":
        return place((0, floats(rng, n * n)), (9216, floats(rng, n * n)))
    if name in ("rmsnorm_f32", "softmax_f32", "argmax_f32", "relu_f32", "stencil_f32", "clip_f32"):
        return place((0, floats(rng, n)))
    if name == "quantize_f32":
        # About one in eight is out of range after scaling by 20.
        return place((0, floats(rng, n, -7.3, 7.3)))
    if name == "table_rows_f32":
        return place((0, floats(rng, 32 * 64)), (8192, words([rng.randrange(32) for _ in range(n)])))
    if name == "fir_f32":
        return place((0, floats(rng, n + 8)), (4096, floats(rng, 8, -0.5, 0.5)))
    if name == "power_f32":
        return place((0, floats(rng, n * 2)))
    if name == "first_difference":
        common = text(rng, n, b"abcdefgh")
        return place((0, common), (4096, common[:-24] + b"?" + common[-23:]))
    if name in ("find_byte", "count_byte", "lower_case"):
        letters = text(rng, n, b"abcdefghijklmnopqrstuvwxyz@AZ[BETAOINSHR    ,.")
        return place((0, letters[:-24] + b"\0" + letters[-23:] if name == "find_byte" else letters))
    if name == "utf8_sequences":
        # A few bytes are wrong, among them the first ones out of range.
        letters = bytearray(utf8(rng, n))
        for byte in b"\x80\xbf\xc0\xc1\xc2\xf4\xf5\xff":
            letters[rng.randrange(n)] = byte
        return place((0, letters))
    if name == "hex_decode":
        return place((0, text(rng, n * 2, b"0123456789abcdefABCDEF")))
    if name == "sum_decimals":
        numbers = b"".join(b"%d%c" % (rng.getrandbits(32) >> rng.randrange(32), rng.choice(b", \n")) for _ in range(n))
        return place((0, numbers[:n]))
    if name == "crc32_table":
        table = []
        for entry in range(256):
            for _ in range(8):
                entry = entry >> 1 ^ (entry & 1) * 0xedb88320
            table.append(entry)
        return place((0, rng.randbytes(n)), (4096, words(table)))
    if name == "sha256_blocks":
        padded, _ = message(rng, n)
        return place((0, words(struct.unpack(f">{n * 16}I", padded))),
                     (4096, words([root_bits(p, 3) for p in primes(64)])),
                     (4352, words([root_bits(p, 2) for p in primes(8)])))
    if name == "chacha20_blocks":
        return place((0, b"expand 32-byte k" + rng.randbytes(48)))
    if name == "hash_probe":
        # 60% full. Two in three lookups find their key.
        keys = [rng.getrandbits(32) | 1 for _ in range(614)]
        wanted = [rng.choice(keys) if rng.randrange(3) else rng.getrandbits(32) | 1 for _ in range(n)]
        return place((0, words(hash_table(rng, keys))), (8192, words(wanted)))
    if name == "binary_search":
        return place((0, words(sorted(rng.getrandbits(32) for _ in range(1024)))),
                     (4096, words([rng.getrandbits(32) for _ in range(n)])))
    if name == "merge_i32":
        return place(*((at, words(sorted(rng.randrange(-2**31, 2**31) for _ in range(n)), "i")) for at in (0, 2048)))
    if name == "list_sum":
        order = list(range(1, n))
        rng.shuffle(order)
        order = [0, *order]
        nodes = [0] * (n * 2)
        for here, after in zip(order, [*order[1:], 0]):
            nodes[here * 2:here * 2 + 2] = after, rng.getrandbits(32)
        return place((0, words(nodes)))
    if name == "leading_zeros_loop":
        return place((0, words([rng.getrandbits(64) >> rng.randrange(64) for _ in range(n)], "Q")))
    # Everything else takes random bytes, and stores none outside its output.
    return place((0, rng.randbytes(8192)))


def kernel_input(name):
    count = COUNTS.get(name, 1024)
    return Input(contents(name, random.Random("armature kernel " + name), count), count)


def numbers(data, kind, n, offset=0):
    return struct.unpack_from(f"<{n}{kind}", data, offset)


def output(name):
    """The result and (offset, bytes) that Python's library expects, if it can tell."""
    data, n = kernel_input(name)
    if name == "sum_u8":
        return sum(data[:n]), None
    if name == "count_byte":
        return data[:n].count(b"e"), None
    if name == "find_byte":
        return data.index(0), None
    if name == "first_difference":
        return n - 24, None
    if name == "lower_case":
        return 0, (4096, data[:n].lower())
    if name == "hex_decode":
        return 0, (4096, bytes.fromhex(data[:n * 2].decode()))
    if name == "crc32_bits" or name == "crc32_table":
        return zlib.crc32(data[:n]), None
    if name == "adler32":
        return zlib.adler32(data[:n]), None
    if name == "sha256_blocks":
        _, plain = message(random.Random("armature kernel " + name), n)
        return 0, (8192, words(struct.unpack(">8I", hashlib.sha256(plain).digest())))
    if name == "argmax_f32":
        values = numbers(data, "f", n)
        return values.index(max(values)), None
    if name == "max_i32":
        return max(numbers(data, "i", n)) & 0xffffffff, None
    if name == "merge_i32":
        return 0, (4096, words(sorted(numbers(data, "i", n * 2)), "i"))
    if name == "list_sum":
        return sum(numbers(data, "I", n * 2)[1::2]), None
    if name == "binary_search":
        table = numbers(data, "I", 1024)
        return sum(sum(x < key for x in table) for key in numbers(data, "I", n, 4096)), None
    if name in ("popcount_loop", "popcount_masks"):
        return sum(x.bit_count() for x in numbers(data, "Q", n)), None
    if name == "leading_zeros_loop":
        return sum(64 - x.bit_length() for x in numbers(data, "Q", n)), None
    if name == "parity_folds":
        return sum(x.bit_count() % 2 for x in numbers(data, "Q", n)), None
    if name == "byte_swap_shifts":
        return 0, (4096, struct.pack(f">{n}I", *numbers(data, "I", n)))
    if name == "bit_reverse_masks":
        return 0, (4096, words([int(f"{x:032b}"[::-1], 2) for x in numbers(data, "I", n)]))
    return None, None
