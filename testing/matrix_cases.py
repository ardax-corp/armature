"""Random typed graphs with an interpreter that knows nothing about targets.

Values are bit patterns. A NaN produced by arithmetic has no defined payload,
so it stays symbolic (ANY_NAN) and may not reach memory or an integer.
"""
from dataclasses import dataclass, field
from fractions import Fraction
import math
import random
import struct

from floating_check import bits, number, saturated

I32, I64, I128, BOOL, F32, F64 = range(6)
VOID = 6
# Two-field C structs and 16-byte vectors. A value is the tuple of its fields or lanes.
FIELDS = {7: (F32, F32), 8: (I32, F32), 9: (F32, I32),
          10: (I64, I64), 11: (F64, F64), 12: (I64, F64), 13: (F64, I64),
          14: (I32,) * 4, 15: (F64,) * 2,
          16: (I64, F64, I64, I64, F64), 17: (F64,) * 3, 18: (F64,) * 4}
SMALL, LARGE, VECTORS = (7, 8, 9), (10, 11, 12, 13), (14, 15)
# Results only. The first parameter or argument is the address to fill.
BUFFERS = (16, 17, 18)
NAMES = ("I32", "I64", "I128", "Bool", "F32", "F64", "Void", "{F32, F32}", "{I32, F32}",
         "{F32, I32}", "{I64, I64}", "{F64, F64}", "{I64, F64}", "{F64, I64}",
         "I32x4", "F64x2", "{I64, F64, I64, I64, F64}", "{F64, F64, F64}", "{F64, F64, F64, F64}")
SIZE = (4, 8, 16, 1, 4, 8, 0, 8, 8, 8, 16, 16, 16, 16, 16, 16, 40, 24, 32)
BITS = (32, 64, 128, 1, 32, 64, 0, 64, 64, 64, 128, 128, 128, 128, 128, 128, 320, 192, 256)
INTEGERS, FLOATS = (I32, I64, I128), (F32, F64)
ANY_NAN = "nan"
MODES = ("nearest", "zero", "down", "up")

APPLY = ("add sub mul and or xor eq lts ltu ne les leu gts gtu ges geu "
         "shl shrs shru rotl rotr divs divu rems remu mulhs mulhu "
         "andnot mins minu maxs maxu").split()
COMPARE = APPLY[6:16]
# These have no 128-bit form.
WORDS_ONLY = APPLY[27:]
FLOAT = ("add", "sub", "mul", "div")
ORDER = "eq ne lt le gt ge ordered unordered".split()
UNARY = "neg abs sqrt swap clz ctz popcount not".split()
CONVERT = ("trunc sext zext wides wideu tobool booltoi32 promote demote bitcast "
           "sat32s sat32u sat64s sat64u sat128s sat128u "
           "tof32s tof32u tof64s tof64u").split()
KINDS = ("const wide apply float compare unary convert select load store loadn storen "
         "call join word slot inline words pack unpack map cast").split()

# Shared data, private slots and callbacks live at fixed interpreter addresses.
# Only the shared and callback addresses reach the compiled code. The first
# page of a WebAssembly memory is free for the client, so the data is there.
DATA, CALLBACK, SLOTS = 0x8000, 0x40000, 0x7000_0000
SHARED = 256
# Booleans own the last bytes so every load of one sees zero or one.
WORDS = SHARED - 32
# The caller's storage for a large result. AArch64 may use a private copy, so
# this address never reaches a compared value.
RESULT = DATA + 0x800


@dataclass
class Block:
    params: list
    nodes: list = field(default_factory=list)
    # ("return", id), ("trap", reason, site), ("jump", edge), ("branch", id, yes, no)
    # or ("switch", id, unsigned, default, (key, edge), ...). An edge is (block, ids).
    exit: tuple = ()
    roles: dict = field(default_factory=dict)

    def push(self, kind, *args):
        self.nodes.append((kind, *args))
        return len(self.params) + len(self.nodes) - 1


@dataclass
class Case:
    blocks: list
    result: int
    # Explicit entry values for a fixed case. Random cases derive theirs.
    vectors: list = None
    # Body of every "inline" node, expanded by armature::inlining.
    inner: object = None


def signed(x, w):
    return x - (1 << w) if x >> (w - 1) else x


def unsigned(x, w):
    return x & ((1 << w) - 1)


def joined(t, v):
    """The bits of a value as they appear in memory."""
    if t not in FIELDS:
        return v
    size = BITS[t] // len(v)
    return sum(x << i * size for i, x in enumerate(v))


def parted(t, v):
    """Inverse of joined."""
    if t not in FIELDS:
        return v
    size = BITS[t] // len(FIELDS[t])
    return tuple(unsigned(v >> at, size) for at in range(0, BITS[t], size))


def width_of(types, node):
    """Result type of a node, given the types of every earlier value."""
    kind, *a = node
    if kind in ("const", "load"):
        return a[0]
    if kind in ("wide", "join"):
        return I128
    if kind == "apply":
        return I32 if a[0] in COMPARE else types[a[1]]
    if kind in ("float", "unary"):
        return types[a[1]]
    if kind == "compare":
        return BOOL
    if kind == "select":
        return types[a[1]]
    if kind in ("store", "storen"):
        return types[a[-1]]
    if kind == "loadn":
        return a[2]
    if kind == "call":
        return I64 if a[3] in (VOID, *BUFFERS) else a[3]
    if kind == "inline":
        return a[1]
    if kind == "words":
        return next(t for t in LARGE if FIELDS[t] == (types[a[0]], types[a[1]]))
    if kind == "word" and types[a[0]] in LARGE:
        return FIELDS[types[a[0]]][a[1]]
    if kind in ("pack", "map", "cast"):
        return a[0]
    if kind == "unpack":
        return F64
    if kind == "convert":
        op, v = a
        fixed = {"trunc": I32, "sext": I64, "zext": I64, "tobool": BOOL,
                 "booltoi32": I32, "promote": F64, "demote": F32}
        if op in fixed:
            return fixed[op]
        if op == "bitcast":
            return {I32: F32, F32: I32, I64: F64, F64: I64}[types[v]]
        for prefix, w in (("wide", I128), ("sat32", I32), ("sat64", I64),
                          ("sat128", I128), ("tof32", F32), ("tof64", F64)):
            if op.startswith(prefix):
                return w
    return I64  # word, slot


def types_of(block):
    types = list(block.params)
    for node in block.nodes:
        types.append(width_of(types, node))
    return types


def edges_of(exit):
    """Every outgoing edge, in encoding order."""
    kind, *a = exit
    if kind == "jump":
        return a
    if kind == "branch":
        return a[1:]
    return [a[2], *(e for _, e in a[3:])] if kind == "switch" else []


def map_exit(exit, value, edge):
    """Rewrite the value IDs and the edges of a block exit."""
    kind, *a = exit
    if kind == "jump":
        return kind, edge(a[0])
    if kind == "branch":
        return kind, value(a[0]), edge(a[1]), edge(a[2])
    if kind == "switch":
        return kind, value(a[0]), a[1], edge(a[2]), *((key, edge(e)) for key, e in a[3:])
    return kind, *map(value, a)


def operand_ids(node):
    """Positions within the node tuple that hold value IDs."""
    kind = node[0]
    return {"apply": (2, 3), "float": (2, 3), "compare": (2, 3), "unary": (2,),
            "convert": (2,), "select": (1, 2, 3), "load": (2,), "store": (1, 3),
            "loadn": (4,), "storen": (2, 4), "call": (1,), "join": (1, 2),
            "word": (1,), "words": (1, 2), "pack": (2,), "unpack": (2,),
            "map": (3, 4), "cast": (2,)}.get(kind, ())


def encode(case):
    out = [case.result, len(case.blocks)]

    def edge(e):
        out.extend([e[0], len(e[1]), *e[1]])

    for b in case.blocks:
        out.extend([len(b.params), *b.params, len(b.nodes)])
        for kind, *a in b.nodes:
            out.append(KINDS.index(kind))
            tables = {"apply": APPLY, "float": FLOAT, "compare": ORDER,
                      "unary": UNARY, "convert": CONVERT}
            if kind in tables:
                a[0] = tables[kind].index(a[0])
            if kind == "call":
                pointer, args, params, result, named = a
                out.extend([pointer, len(args), *args, *params, result, named])
            elif kind == "map":
                out.extend([a[0], (FLOAT if a[0] == 15 else APPLY).index(a[1]), *a[2:]])
            elif kind == "inline":
                out.extend([len(a[0]), *a[0], a[1]])
            else:
                out.extend(map(int, a))
        kind, *a = b.exit
        out.append(("return", "trap", "jump", "branch", "switch").index(kind))
        if kind == "switch":
            out.extend([a[0], int(a[1]), len(a) - 3])
            edge(a[2])
            for key, e in a[3:]:
                out.append(key)
                edge(e)
        else:
            out.extend([] if kind == "jump" else a[:1] if kind == "branch" else a)
            for e in edges_of(b.exit):
                edge(e)
    text = " ".join(map(str, out))
    return f"{text} 1 {encode(case.inner)}" if case.inner else f"{text} 0"


# --- interpreter ---

def arithmetic(op, x, y, w):
    sx, sy, n = signed(x, w), signed(y, w), y % w
    if op[:3] in ("div", "rem"):
        a, b = (sx, sy) if op.endswith("s") else (x, y)
        if b:
            q = abs(a) // abs(b) * (-1 if (a < 0) != (b < 0) else 1)
            r = a - q * b
        else:
            q, r = -1, a
        v = q if op.startswith("div") else r
    else:
        v = {"add": x + y, "sub": x - y, "mul": x * y, "and": x & y, "or": x | y, "xor": x ^ y,
             "eq": x == y, "ne": x != y, "lts": sx < sy, "les": sx <= sy, "gts": sx > sy,
             "ges": sx >= sy, "ltu": x < y, "leu": x <= y, "gtu": x > y, "geu": x >= y,
             "shl": x << n, "shrs": sx >> n, "shru": x >> n,
             "rotl": (x << n) | (x >> (w - n)), "rotr": (x >> n) | (x << (w - n)),
             "mulhs": (sx * sy) >> w, "mulhu": (x * y) >> w, "andnot": x & ~y,
             "mins": min(sx, sy), "maxs": max(sx, sy), "minu": min(x, y), "maxu": max(x, y)}[op]
    return unsigned(int(v), w)


def rounded(value, w, mode, negative=False):
    """Round an exact rational once. The flag supplies the sign of zero."""
    if value:
        negative = value < 0
    precision, least, most = (24, -149, 128) if w == 32 else (53, -1074, 1024)
    a = abs(value)
    if a == 0:
        return bits(-0. if negative else 0., w)
    top = a.numerator.bit_length() - a.denominator.bit_length()
    if a < Fraction(2) ** top:
        top -= 1
    unit = max(top - precision + 1, least)
    scaled = a / Fraction(2) ** unit
    n = scaled.numerator // scaled.denominator
    rest = scaled - n
    away = {"nearest": rest > Fraction(1, 2) or (rest == Fraction(1, 2) and n & 1),
            "zero": False, "down": negative and rest, "up": not negative and rest}[mode]
    n += bool(away)
    if n >> (most - unit if most > unit else 0):
        infinite = mode == "nearest" or mode == ("down" if negative else "up")
        result = bits(math.inf, w) - (not infinite)
    else:
        result = bits(math.ldexp(n, unit), w)
    return result | negative << (w - 1)


def real(op, x, y, w, mode):
    """One IEEE operation. Only special values use host arithmetic."""
    if op == "sub":
        y = -y
    if math.isnan(x) or math.isnan(y):
        return ANY_NAN
    sign = math.copysign(1, x) * math.copysign(1, y) < 0
    if op in ("add", "sub"):
        if math.isinf(x) or math.isinf(y):
            return ANY_NAN if x == -y else bits(x + y, w)
        both = math.copysign(1, x) < 0 and math.copysign(1, y) < 0
        cancel = mode == "down" and (x != 0 or sign)
        return rounded(Fraction(x) + Fraction(y), w, mode, both or cancel)
    if op == "mul":
        if math.isinf(x) or math.isinf(y):
            return ANY_NAN if x == 0 or y == 0 else bits(-math.inf if sign else math.inf, w)
        return rounded(Fraction(x) * Fraction(y), w, mode, sign)
    if (math.isinf(x) and math.isinf(y)) or x == y == 0:
        return ANY_NAN
    if math.isinf(x) or y == 0:
        return bits(-math.inf if sign else math.inf, w)
    return rounded(Fraction(0) if math.isinf(y) else Fraction(x) / Fraction(y), w, mode, sign)


def root(x, w, mode):
    if math.isnan(x) or x < 0:
        return ANY_NAN
    if x == 0 or math.isinf(x):
        return bits(x, w)
    exact = Fraction(x) * 4 ** 1200
    whole = math.isqrt(int(exact))
    # A set low bit records that digits were lost below the whole part.
    return rounded(Fraction(2 * whole + (whole * whole != exact), 2 ** 1201), w, mode)


def floating(value, w):
    return math.nan if value is ANY_NAN else number(value, w)


def exact(value):
    if value is ANY_NAN:
        raise ValueError("unspecified NaN payload escapes")
    return value


def unary(op, x, t, mode):
    w = BITS[t]
    if op == "sqrt":
        return root(floating(x, w), w, mode)
    if op in ("neg", "abs"):
        if x is ANY_NAN:
            return x
        sign = 1 << (w - 1)
        return x ^ sign if op == "neg" else x & ~sign
    if op == "not":
        return x ^ 1
    if op == "swap":
        return int.from_bytes(x.to_bytes(w // 8, "big"), "little")
    if op == "popcount":
        return x.bit_count()
    if op == "clz":
        return w - x.bit_length()
    return (x & -x).bit_length() - 1 if x else w


def convert(op, x, source, target, mode):
    a, b = BITS[source], BITS[target]
    if op in ("trunc", "zext", "wideu", "booltoi32"):
        return unsigned(x, b)
    if op in ("sext", "wides"):
        return unsigned(signed(x, a), b)
    if op == "tobool":
        return int(x != 0)
    if op == "bitcast":
        return exact(x)
    if op in ("promote", "demote"):
        v = floating(x, a)
        if math.isnan(v):
            return ANY_NAN
        return bits(v, b) if math.isinf(v) else rounded(Fraction(v), b, mode, math.copysign(1, v) < 0)
    if op.startswith("sat"):
        return saturated(floating(x, a), b, op.endswith("s"))
    return rounded(Fraction(signed(x, a) if op.endswith("s") else x), b, mode)


def reply(index, args, memory):
    """Result bits and the single memory byte a callback changes."""
    n = index + 1
    leaves = (x for _, v in args for x in (v if isinstance(v, tuple) else (v,)))
    for i, v in enumerate(leaves):
        n += (2 * i + 1) * (0 if v is ANY_NAN else v)
    n = unsigned(n * 0x9E3779B97F4A7C15, 128) >> 20
    return n, n % WORDS


def reply_value(n, t):
    if t == VOID:
        return 0
    if t in FIELDS:
        return tuple(reply_value(x, f) for x, f in zip((n >> 20 * i for i in range(5)), FIELDS[t]))
    if t in FLOATS:
        special = (0., -0., math.inf, -math.inf, math.nan, 1e-310, 3e38, 0.1)
        x = special[n >> 3 & 7] if n & 7 == 0 else ((n >> 3) % 4001 - 2000) / 16
        return bits(x, BITS[t])
    return unsigned(n, BITS[t])


def has_nan(t, v):
    """Collapse NaNs: calls and returns may carry an unspecified payload."""
    if t in FIELDS:
        return tuple(map(has_nan, FIELDS[t], v))
    if t in FLOATS and (v is ANY_NAN or math.isnan(number(v, BITS[t]))):
        return ANY_NAN
    return v


def interpret(case, args, memory, mode):
    """Return ("return", value) or ("trap", reason, site), memory and calls.

    A call is its callback, typed arguments, the memory it sees, its result type
    and the number of named parameters, or -1 if the callee is not variadic.
    """
    shared, events = bytearray(memory), []
    outcome = run_graph(case, args, shared, events, mode, [0])
    if outcome[0] == "return":
        outcome = "return", has_nan(case.result, outcome[1])
    return outcome, bytes(shared), events


def run_graph(case, args, shared, events, mode, allocated):
    slots, objects = {}, {}
    if case.result in BUFFERS:
        slots[RESULT] = [None] * SIZE[case.result]

    def span(address, size):
        if DATA <= address and address + size <= DATA + SHARED:
            return shared, address - DATA
        base = RESULT if address >> 16 == RESULT >> 16 else address >> 16 << 16
        slot, at = slots.get(base), address - base
        if slot is None or not 0 <= at <= len(slot) - size:
            raise ValueError("out-of-bounds access")
        return slot, at

    def read(address, size):
        data, at = span(address, size)
        if data is not shared and None in data[at:at + size]:
            raise ValueError("uninitialized read")
        return int.from_bytes(bytes(data[at:at + size]), "little")

    def write(address, size, value):
        data, at = span(address, size)
        data[at:at + size] = (exact(value) & ((1 << 8 * size) - 1)).to_bytes(size, "little")

    dest = 0
    for _ in range(4000):
        block = case.blocks[dest]
        types, v = types_of(block), list(args)
        for node in block.nodes:
            kind, *a = node
            t = types[len(v)]
            if kind == "const":
                r = unsigned(a[1], BITS[t])
            elif kind == "wide":
                r = unsigned(a[0], 64) | unsigned(a[1], 64) << 64
            elif kind == "join":
                r = v[a[0]] | v[a[1]] << 64
            elif kind == "words":
                r = v[a[0]], v[a[1]]
            elif kind == "word" and types[a[0]] in LARGE:
                r = v[a[0]][a[1]]
            elif kind == "pack":
                r = parted(t, exact(v[a[1]]))
            elif kind == "unpack":
                r = joined(a[0], v[a[1]])
            elif kind == "word":
                r = unsigned(joined(types[a[0]], v[a[0]]) >> 64 * a[1], 64)
            elif kind == "cast":
                r = parted(t, joined(types[a[1]], v[a[1]]))
            elif kind == "map":
                lane, rows = FIELDS[t][0], zip(v[a[2]], v[a[3]])
                if lane in FLOATS:
                    r = tuple(real(a[1], *(floating(x, 64) for x in row), 64, mode) for row in rows)
                else:
                    r = tuple(arithmetic(a[1], *row, 32) for row in rows)
            elif kind == "apply":
                r = arithmetic(a[0], v[a[1]], v[a[2]], BITS[types[a[1]]])
            elif kind == "float":
                x, y = (floating(v[i], BITS[t]) for i in a[1:])
                r = real(a[0], x, y, BITS[t], mode)
            elif kind == "compare":
                x, y = (floating(v[i], BITS[types[a[1]]]) for i in a[1:])
                nan = math.isnan(x) or math.isnan(y)
                r = int({"eq": x == y, "ne": x != y, "lt": x < y, "le": x <= y, "gt": x > y,
                         "ge": x >= y, "ordered": not nan, "unordered": nan}[a[0]])
            elif kind == "unary":
                r = unary(a[0], v[a[1]], t, mode)
            elif kind == "convert":
                r = convert(a[0], v[a[1]], types[a[1]], t, mode)
            elif kind == "select":
                r = v[a[1] if v[a[0]] else a[2]]
            elif kind == "load":
                r = parted(t, read(v[a[1]] + a[2], SIZE[t]))
            elif kind == "store":
                r = v[a[2]]
                write(v[a[0]] + a[1], SIZE[t], joined(t, r))
            elif kind == "loadn":
                w = 8 << a[0]
                r = read(v[a[3]] + a[4], w // 8)
                r = unsigned(signed(r, w) if a[1] == 0 else r, BITS[t])
            elif kind == "storen":
                r = v[a[3]]
                write(v[a[1]] + a[2], 1 << a[0], r)
            elif kind == "slot":
                # Each evaluation names the same object. Contents persist.
                if (dest, len(v)) not in objects:
                    allocated[0] += 1
                    objects[dest, len(v)] = SLOTS + (allocated[0] << 16)
                r = objects[dest, len(v)]
                slots.setdefault(r, [None] * a[0])
            elif kind == "inline":
                outcome = run_graph(case.inner, [v[i] for i in a[0]], shared, events, mode, allocated)
                if outcome[0] == "trap":
                    return outcome
                r = outcome[1]
            else:
                index = (v[a[0]] - CALLBACK) // 16
                if not 0 <= index < 16 or (v[a[0]] - CALLBACK) % 16:
                    raise ValueError("invalid callback")
                args = [*zip(a[2], a[1])][a[3] in BUFFERS:]
                values = [(w, has_nan(w, v[i])) for w, i in args]
                events.append((index, values, bytes(shared), a[3], a[4]))
                n, touched = reply(index, values, shared)
                shared[touched] ^= 0xff
                r = reply_value(n, a[3])
                if a[3] in BUFFERS:
                    write(v[a[1][0]], SIZE[a[3]], joined(a[3], r))
                    r = v[a[1][0]]
            v.append(r)
        kind, *a = block.exit
        if kind == "return" and case.result in BUFFERS:
            if v[a[0]] != RESULT:
                raise ValueError("returned another address")
            return "return", parted(case.result, read(RESULT, SIZE[case.result]))
        if kind == "return":
            return "return", v[a[0]]
        if kind == "trap":
            return "trap", v[a[0]], v[a[1]]
        if kind == "switch":
            w = BITS[types[a[0]]]
            dest, ids = next((e for key, e in a[3:] if unsigned(key, w) == v[a[0]]), a[2])
        else:
            dest, ids = a[0] if kind == "jump" else a[1 if v[a[0]] else 2]
        args = [v[i] for i in ids]
    raise ValueError("unbounded case")


# --- generator ---

SPECIAL = (0, 1, -1, 2, 7, 255, 1 << 32, -(1 << 32), (1 << 32) + 1,
           0x7fffffff, -0x80000000, 0x80000000, (1 << 63) - 1, -(1 << 63))
DOUBLES = (0., -0., 1., -1.5, 0.1, 1e-310, 1e300, -3e38, 2147483648., 9.3e18, -1e19,
           3.5e38, math.inf, -math.inf, math.nan)


def literal(rng, t):
    """A signed 64-bit payload for Node::Const."""
    if t == BOOL:
        return rng.randrange(2)
    if t in FLOATS:
        return signed(bits(rng.choice(DOUBLES), BITS[t]), 64)
    return rng.choice([rng.choice(SPECIAL), rng.randrange(-5000, 5000),
                       rng.randrange(-(1 << 63), 1 << 63)])


class Builder:
    def __init__(self, rng, block, types, passed=None):
        self.rng, self.b, self.allowed = rng, block, types
        # What calls may pass and return.
        self.passed = passed or types
        self.pool = {t: [] for t in range(len(NAMES))}
        self.exact = set()
        for i, t in enumerate(block.params):
            if i not in block.roles.values():
                self.pool[t].append(i)

    def push(self, t, *node, exact=False):
        i = self.b.push(*node)
        self.pool[t].append(i)
        if exact:
            self.exact.add(i)
        return i

    def const(self, t):
        if t == I128 and self.rng.randrange(2):
            return self.push(t, "wide", literal(self.rng, I64), literal(self.rng, I64))
        if t in LARGE:
            return self.push(t, "words", *map(self.value, FIELDS[t]))
        if t in VECTORS:
            if I128 in self.allowed and self.rng.randrange(2):
                return self.push(t, "cast", t, self.value(I128), exact=True)
            pair = self.b.push("words", self.value(I64), self.value(I64))
            return self.push(t, "cast", t, pair, exact=True)
        if t in SMALL:
            return self.push(t, "pack", t, self.storable(F64), exact=True)
        return self.push(t, "const", t, literal(self.rng, t), exact=True)

    def value(self, t):
        ids = self.pool[t]
        if not ids or self.rng.randrange(8) == 0:
            return self.const(t)
        # Recent values keep chains alive. Older ones extend live ranges.
        return self.rng.choice(ids[-4:] if self.rng.randrange(2) else ids)

    def flag(self):
        return self.value(BOOL if BOOL in self.allowed and self.rng.randrange(2) else I32)

    def storable(self, t):
        """A value with known bits, replacing any NaN made by arithmetic."""
        v = self.value(t)
        if t in VECTORS and v not in self.exact:
            return self.const(t)
        if t not in FLOATS or v in self.exact:
            return v
        ok = self.push(BOOL, "compare", "ordered", v, v)
        return self.push(t, "select", ok, v, self.const(t), exact=True)

    def address(self, t, size):
        """Base ID and displacement of an aligned shared location."""
        rng, b = self.rng, self.b
        base = b.roles["base"]
        if t == BOOL:
            return base, WORDS + rng.randrange(32)
        at = rng.randrange(WORDS // size) * size
        shape = rng.randrange(4)
        if shape == 0:
            # A scaled index gives the targets a chance to fold the address.
            scale = {1: 0, 2: 1, 4: 2, 8: 3, 16: 4}[size]
            index = b.push("apply", "and", self.value(I64), b.push("const", I64, 7))
            if scale:
                index = b.push("apply", "shl", index, b.push("const", I64, scale))
            return b.push("apply", "add", base, index), 0
        if shape == 1:
            delta = rng.choice((-2048, -256, 16, 4096, 32768))
            return b.push("apply", "add", base, b.push("const", I64, delta)), at - delta
        return base, at

    def checked(self, w, sign, op):
        """Mirror armature::checked. Returns the wrapped result and the flag."""
        b, x, y = self.b, self.value(w), self.value(w)
        low = b.push("apply", op, x, y)
        if sign == "u":
            if op == "mul":
                high = b.push("apply", "mulhu", x, y)
                return low, b.push("apply", "ne", high, b.push("const", w, 0))
            return low, b.push("apply", "ltu", *((low, x) if op == "add" else (x, y)))
        if op == "mul":
            high = b.push("apply", "mulhs", x, y)
            top = b.push("apply", "shrs", low, b.push("const", w, BITS[w] - 1))
            return low, b.push("apply", "ne", high, top)
        zero = b.push("const", w, 0)
        first = b.push("apply", "xor", x, low)
        other = b.push("apply", "xor", y, low if op == "add" else x)
        return low, b.push("apply", "lts", b.push("apply", "and", first, other), zero)

    def slot(self):
        """Write and read back a private object, including partial reads."""
        rng, b = self.rng, self.b
        size = rng.choice((16, 32, 48))
        p = b.push("slot", size, 16 if {I128, *VECTORS} & set(self.allowed) else 8)
        known = []
        for _ in range(rng.randint(1, 4)):
            t = rng.choice([x for x in self.allowed if x != BOOL and x not in LARGE])
            at = rng.randrange(size // SIZE[t]) * SIZE[t]
            b.push("store", p, at, self.storable(t))
            known.append((at, SIZE[t]))
        for _ in range(rng.randint(1, 3)):
            at, count = rng.choice(known)
            t = rng.choice([x for x in self.allowed if x != BOOL and x not in LARGE and SIZE[x] <= count])
            self.push(t, "load", t, p, at, exact=True)
            sign = rng.randrange(2)
            self.push(I64, "loadn", 0, sign, I64, p, at + rng.randrange(count))

    def fill(self, p, fields, at=0):
        """Store struct fields through an address, in any order."""
        rows = [*enumerate(fields)]
        for i, t in self.rng.sample(rows, len(rows)):
            self.b.push("store", p, at + 8 * i, self.storable(t))

    def fetch(self, t, result):
        """Call for a large struct and read some of its fields."""
        rng, b = self.rng, self.b
        mine = b.roles.get("result")
        # A wrapper can hand on its own buffer. Otherwise the call gets a local one.
        own = t == result and rng.randrange(2)
        p = mine if own else b.push("slot", SIZE[t], 8)
        params = [rng.choice(self.passed) for _ in range(rng.choice((0, 1, 3, 7, 10, 14)))]
        args = [self.value(t) for t in params]
        got = b.push("call", b.roles["callback"], (p, *args), (I64, *params), t, -1)
        for i, f in rng.sample([*enumerate(FIELDS[t])], rng.randrange(len(FIELDS[t]) + 1)):
            self.push(f, "load", f, rng.choice((p, got)), 8 * i, exact=True)
        return own

    def call(self, last=None):
        """Call with random arguments. A last call returns the given type."""
        rng, b = self.rng, self.b
        index = rng.randrange(8)
        pointer = b.roles["callback"]
        if index:
            pointer = b.push("apply", "add", pointer, b.push("const", I64, 16 * index))
        params = [rng.choice(self.passed) for _ in range(rng.choice((0, 1, 3, 7, 10, 14)))]
        result = rng.choice([*self.passed, VOID])
        named = -1
        if last is not None:
            result = last
        elif rng.randrange(4) == 0:
            # C promotes unnamed arguments. The IR takes scalars up to 64 bits.
            named = rng.randint(0, len(params))
            plain = [t for t in self.allowed if t != I128 and t not in FIELDS]
            params = [t if t in plain else rng.choice(plain) for t in params]
            promoted = {BOOL: I32, F32: F64 if F64 in plain else I32}
            params = [t if i < named else promoted.get(t, t) for i, t in enumerate(params)]
            result = result if result in (*plain, VOID) else rng.choice(plain)
        args = [self.value(t) for t in params]
        node = ("call", pointer, tuple(args), tuple(params), result, named)
        if result == VOID:
            b.push(*node)
        else:
            return self.push(result, *node, exact=True)

    def step(self):
        rng = self.rng
        t = rng.choice(self.allowed)
        action = rng.randrange(20)
        if t in FIELDS:
            self.record(t, action)
        elif action == 0:
            size = rng.randrange(2)
            base, at = self.address(I64, 1 << size)
            w = rng.choice((I32, I64))
            self.push(w, "loadn", size, rng.randrange(2), w, base, at)
        elif action == 1:
            size = rng.randrange(2)
            value = self.value(rng.choice((I32, I64)))
            base, at = self.address(I64, 1 << size)
            self.b.push("storen", size, base, at, value)
        elif action in (2, 3):
            base, at = self.address(t, SIZE[t])
            self.push(t, "load", t, base, at, exact=True)
        elif action in (4, 5):
            value = self.storable(t)
            base, at = self.address(t, SIZE[t])
            self.b.push("store", base, at, value)
        elif action == 6:
            x, y = self.value(t), self.value(t)
            self.push(t, "select", self.flag(), x, y)
        elif action in (7, 8, 9):
            self.convert()
        elif action == 10 and t in INTEGERS:
            low, bad = self.checked(t, rng.choice("su"), rng.choice(("add", "sub", "mul")))
            self.pool[t].append(low)
            self.pool[I32].append(bad)
        elif t == BOOL:
            if rng.randrange(3):
                op = rng.choice(("and", "or", "xor", "eq", "ne"))
                self.push(I32 if op in COMPARE else BOOL, "apply", op, self.value(t), self.value(t))
            else:
                self.push(BOOL, "unary", "not", self.value(t))
        elif t in FLOATS:
            kind = rng.randrange(6)
            if kind < 4:
                self.push(t, "float", rng.choice(FLOAT), self.value(t), self.value(t))
            elif kind == 4:
                self.push(t, "unary", rng.choice(UNARY[:3]), self.value(t))
            else:
                self.push(BOOL, "compare", rng.choice(ORDER), self.value(t), self.value(t))
        elif rng.randrange(8) == 0:
            self.push(t, "unary", rng.choice(UNARY[3:7]), self.value(t))
        elif t != I128 and rng.randrange(8) == 0:
            self.native_form(t)
        else:
            op = rng.choice(APPLY[:-len(WORDS_ONLY)] if t == I128 else APPLY)
            self.push(I32 if op in COMPARE else t, "apply", op, self.value(t), self.value(t))

    def native_form(self, t):
        """Shapes that one optional instruction can replace, and near misses."""
        rng, b = self.rng, self.b
        x, y = self.value(t), self.value(t)
        if rng.randrange(2):
            ones = b.push("const", t, rng.choice((-1, -1, -1, 1)))
            inverse = b.push("apply", "xor", *rng.choice(((y, ones), (y, ones), (ones, y))))
            self.push(t, "apply", "and", *rng.choice(((x, inverse), (inverse, x))))
            return
        flag = b.push("apply", rng.choice(COMPARE), x, y)
        if rng.randrange(3) == 0:
            flag = b.push("convert", "tobool", flag)
        other = self.value(t) if rng.randrange(8) == 0 else y
        self.push(t, "select", flag, *rng.choice(((x, other), (other, x))))

    def record(self, t, action):
        """Build, take apart, load or store a struct or vector."""
        rng = self.rng
        if action < 6:
            self.const(t)
        elif t in VECTORS and action < 10:
            op = rng.choice(FLOAT if t == 15 else ("add", "sub", "xor", "mul"))
            self.push(t, "map", t, op, self.value(t), self.value(t), exact=t == 14)
        elif t in VECTORS and action < 12:
            self.push(I64, "word", self.storable(t), rng.randrange(2))
        elif t in VECTORS and action < 14:
            u = rng.choice([u for u in (I128, *VECTORS) if u != t and u in self.allowed])
            self.push(u, "cast", u, self.storable(t), exact=True)
        elif t in LARGE:
            i = rng.randrange(2)
            self.push(FIELDS[t][i], "word", self.value(t), i)
        elif action < 12:
            self.push(F64, "unpack", t, self.value(t), exact=True)
        elif action < 16:
            self.push(t, "load", t, *self.address(t, SIZE[t]), exact=True)
        else:
            value = self.storable(t)
            self.b.push("store", *self.address(t, SIZE[t]), value)

    def lanes(self):
        """Adjacent integer updates that the SLP pass can pack."""
        rng, b, base = self.rng, self.b, self.b.roles["base"]
        t = rng.choice([x for x in self.allowed if x in (I32, I64)])
        size, count = SIZE[t], 16 // SIZE[t]
        x, y, out = (rng.randrange(WORDS // 16) * 16 + rng.choice((0, 0, size)) for _ in range(3))
        x, y, out = (min(at, WORDS - 16) for at in (x, y, out))
        op = rng.choice(("add", "sub", "xor", "and", "or", "mul"))
        rows = [(b.push("load", t, base, x + i * size), b.push("load", t, base, y + i * size))
                for i in range(count)]
        values = [b.push("apply", op, *row) for row in rows]
        for i, v in enumerate(values):
            b.push("store", base, out + i * size, v)

    def inline(self, body):
        args = []
        entry = body.blocks[0]
        for i, t in enumerate(entry.params):
            role = next((name for name, at in entry.roles.items() if at == i), None)
            if role == "count":
                args.append(self.b.push("const", I64, self.rng.randint(1, 3)))
            else:
                args.append(self.b.roles[role] if role else self.value(t))
        self.push(body.result, "inline", tuple(args), body.result)

    def convert(self):
        rng, allowed = self.rng, self.allowed
        rules = [("trunc", I64, I32), ("sext", I32, I64), ("zext", I32, I64),
                 ("tobool", I32, BOOL), ("tobool", I64, BOOL), ("booltoi32", BOOL, I32)]
        for sign in "su":
            rules += [("wide" + sign, I32, I128), ("wide" + sign, I64, I128)]
            for x in INTEGERS:
                rules += [("tof32" + sign, x, F32), ("tof64" + sign, x, F64)]
                rules += [(f"sat{BITS[x]}{sign}", y, x) for y in FLOATS]
        rules += [("trunc", I128, I32), ("tobool", I128, BOOL), ("promote", F32, F64),
                  ("demote", F64, F32), ("bitcast", I32, F32), ("bitcast", I64, F64),
                  ("bitcast", F32, I32), ("bitcast", F64, I64),
                  ("join", I64, I128), ("word", I128, I64)]
        op, a, t = rng.choice([r for r in rules if r[1] in allowed and r[2] in allowed])
        if op == "join":
            self.push(t, "join", self.value(a), self.value(a))
        elif op == "word":
            self.push(t, "word", self.value(a), rng.randrange(2))
        elif op == "bitcast":
            self.push(t, "convert", op, self.storable(a), exact=True)
        else:
            self.push(t, "convert", op, self.value(a))

    def edge(self, target, block, count=None):
        args = []
        for i, t in enumerate(block.params):
            role = next((name for name, at in block.roles.items() if at == i), None)
            if role == "count" and count is not None:
                args.append(count)
            elif role:
                args.append(self.b.roles[role])
            else:
                args.append(self.value(t))
        return target, args


PROFILES = ((I32, I64, BOOL), (I64, I32, BOOL, F32, F64), (I64, I32, I128, BOOL),
            (I64, I32, BOOL, I128, F32, F64), (I32, I64, F32),
            (I64, I32, F64, F32, I64, F64, BOOL, *SMALL, *LARGE, *VECTORS),
            (I64, I32, F64, F32, I128, BOOL, *VECTORS))


def shape(rng, types, count, buffer=0):
    params = [rng.choice(types) for _ in range(count)]
    roles = {}
    for name in ("base", "callback", "count"):
        at = rng.randint(0, len(params))
        params.insert(at, I64)
        roles = {k: v + (v >= at) for k, v in roles.items()}
        roles[name] = at
    if buffer:
        # The signature puts the result address first.
        at = 0 if buffer == 1 else rng.randint(0, len(params))
        params.insert(at, I64)
        roles = {"result": at, **{k: v + (v >= at) for k, v in roles.items()}}
    return Block(params, roles=roles)


def generate(seed, banned=()):
    """One program. Signatures leave out the banned types, which its body still uses."""
    rng = random.Random(seed * 7919 + 13)
    types = PROFILES[seed % len(PROFILES)]
    if seed % 4 == 3:
        return Rounds(rng).case()
    plain = [t for t in types if t not in FIELDS]
    inner = graph(rng, plain, rng.choice((1, 1, 2, 3)), (1, 3, 7), (0, 2, 5), banned, slots=False) \
        if seed % 3 == 0 else None
    return graph(rng, types, rng.choice((1, 2, 3, 5, 7)), (2, 6, 12, 24), (0, 2, 6, 14, 26), banned, inner)


class Rounds:
    """Loops and tests that often repeat a load, a test or an operation of an
    earlier block. Few addresses and small literals make values meet again."""
    RELATIONS = "eq", "ne", "lts", "ltu", "les", "leu", "gts", "gtu", "ges", "geu"

    def __init__(self, rng):
        self.rng, self.blocks, self.tests = rng, [], []
        self.names = ["base", "callback", *(f"v{i}" for i in range(rng.randint(2, 5)))]
        self.begin(self.names)

    def begin(self, names):
        names = list(names)
        if self.blocks:
            self.rng.shuffle(names)
        self.b = Block([I64] * len(names), roles={n: i for i, n in enumerate(names) if n in ("base", "callback")})
        self.b.names, self.b.place, self.b.shared = names, len(self.blocks), []
        self.env = {n: i for i, n in enumerate(names)}
        self.blocks.append(self.b)
        return self.b

    def edge(self, block, env=None):
        return block.place, [(env or self.env)[n] for n in block.names]

    def small(self):
        return self.b.push("const", I64, self.rng.randrange(-2, 7))

    def value(self):
        return self.small() if self.rng.randrange(4) == 0 else \
            self.env[self.rng.choice([n for n in self.env if n not in ("base", "callback")])]

    def address(self):
        rng, b = self.rng, self.b
        base = self.env["base"]
        if rng.randrange(3) == 0:
            # Offsets up to 16, and room for a displacement. Accesses of one
            # block often share the product or the whole sum.
            if b.shared and rng.randrange(3):
                offset, sums = rng.choice(b.shared)
            else:
                k = rng.randrange(1, 4)
                index = b.push("apply", "and", self.value(), b.push("const", I64, 16 >> k))
                offset = b.push("apply", "shl", index, b.push("const", I64, k)) if rng.randrange(2) else \
                    b.push("apply", "mul", *rng.sample((index, b.push("const", I64, 1 << k)), 2))
                sums = []
                b.shared.append((offset, sums))
            if not sums or rng.randrange(2):
                sums.append(b.push("apply", "add", *rng.sample((base, offset), 2)))
            return rng.choice(sums), rng.choice((0, 0, 8))
        if rng.randrange(4) == 0:
            return b.push("apply", "add", base, b.push("const", I64, 8)), rng.choice((-8, 0))
        return base, 8 * rng.randrange(4)

    def flag(self):
        rng, b = self.rng, self.b
        if self.tests and rng.randrange(2):
            # Ask again, perhaps about values that have changed since.
            op, x, y = rng.choice(self.tests)
            op = rng.choice((op, op, rng.choice(self.RELATIONS)))
        else:
            op, x = rng.choice(self.RELATIONS), rng.choice([n for n in self.env if n[0] == "v"])
            y = rng.choice([n for n in self.env if n[0] == "v"] + [0, 1, 3, 3])
            self.tests.append((op, x, y))
        sides = [self.env[v] if isinstance(v, str) else b.push("const", I64, v) for v in (x, y)]
        if rng.randrange(5) == 0:
            sides.reverse()
        return b.push("apply", op, *sides)

    def step(self, depth):
        rng, b = self.rng, self.b
        name = rng.choice([n for n in self.env if n[0] == "v"])
        kind = rng.randrange(12)
        if kind < 3:
            self.env[name] = b.push("load", I64, *self.address())
        elif kind == 3:
            p, at = self.address()
            self.env[name] = b.push("loadn", rng.randrange(2), rng.randrange(2), I64, p, at + rng.choice((0, 0, 2)))
        elif kind == 4:
            b.push("store", *self.address(), self.value())
        elif kind < 8:
            op = rng.choice(("add", "add", "sub", "mul", "xor", "shl", "and", "shru"))
            self.env[name] = b.push("apply", op, self.value(), self.value())
        elif kind == 8 and rng.randrange(3) == 0:
            args = rng.sample([v for n, v in self.env.items() if n[0] == "v"], rng.randrange(2))
            self.env[name] = b.push("call", self.env["callback"], tuple(args), (I64,) * len(args), I64, -1)
        elif kind < 11 and depth < 3:
            self.choose(depth + 1)
        elif depth < 3 and len(self.blocks) < 24:
            self.repeat(depth + 1)

    def steps(self, depth):
        for _ in range(self.rng.randint(1, 5)):
            self.step(depth)

    def choose(self, depth):
        before, env, flag = self.b, dict(self.env), self.flag()
        arms = []
        for _ in range(self.rng.randint(1, 2)):
            start = self.begin(env)
            self.steps(depth)
            arms.append((start, self.b, self.env))
        # A variable of an inner loop ends with it, so all arms share env.
        end = self.begin(env)
        first = self.edge(arms[0][0], env)
        other = self.edge(arms[1][0] if len(arms) > 1 else end, env)
        before.exit = ("branch", flag, *((first, other) if self.rng.randrange(2) else (other, first)))
        for _, last, now in arms:
            last.exit = ("jump", self.edge(end, now))

    def repeat(self, depth):
        rng, count = self.rng, f"c{depth}"
        outside = list(self.env)
        self.env[count] = self.b.push("const", I64, rng.randint(1, 3))
        before, env = self.b, self.env
        head = self.begin(env)
        before.exit = ("jump", self.edge(head, env))
        bottom = rng.randrange(2)
        if not bottom:
            if rng.randrange(2):
                self.step(3)
            test, now = self.b.push("apply", "gts", self.env[count], self.b.push("const", I64, 0)), self.env
            body = self.begin(env)
            out = [(head, test, body, now)]
        self.steps(depth)
        last = self.b
        self.env[count] = last.push("apply", "sub", self.env[count], last.push("const", I64, 1))
        now = self.env
        if bottom:
            test = last.push("apply", "gts", now[count], last.push("const", I64, 0))
            out = [(last, test, head, now)]
        else:
            last.exit = ("jump", self.edge(head, now))
        end = self.begin(outside)
        for block, test, go, now in out:
            block.exit = ("branch", test, self.edge(go, now), self.edge(end, now))

    def case(self):
        for _ in range(self.rng.randint(3, 8)):
            self.step(0)
        b = self.b
        total = b.push("const", I64, 0)
        for name, v in self.env.items():
            if name[0] == "v":
                total = b.push("apply", "xor", b.push("apply", "rotl", total, b.push("const", I64, 9)), v)
        b.exit = ("return", total)
        return Case(self.blocks, I64)


def graph(rng, types, stages, steps, pressure, banned, inner=None, slots=True):
    # Inlining rejects bodies that own a slot, so those are built without one.
    passed = [t for t in types if t not in banned]
    result = rng.choice(passed)
    buffers = BUFFERS if slots and {I64, F64} <= set(types) else ()
    if buffers and rng.randrange(3) == 0:
        result = rng.choice(buffers)
    blocks = [shape(rng, types if i else passed, rng.choice((0, 2, 5, 11, 20)), result in BUFFERS and 1 + (i > 0))
              for i in range(stages)]
    # A trap receives values over an ordinary edge from any failed check.
    traps = [Block([I64, I64]) for _ in range(rng.randrange(3))]
    for i, t in enumerate(traps):
        reason = t.push("const", I64, literal(rng, I64)) if i else 1
        if rng.randrange(2):
            reason = t.push("apply", "xor", reason, 0)
        t.exit = ("trap", reason, 0)
    for i, b in enumerate(blocks):
        g = Builder(rng, b, types, passed)
        # Values defined early and read by the exit stay live across calls.
        live = [(t, g.const(t)) for t in rng.choices(types, k=rng.choice(pressure))]
        live = [(t, g.push(t, "apply", "xor", v, g.value(t)) if t in (*INTEGERS, BOOL) else v)
                for t, v in live]
        for _ in range(rng.choice(steps)):
            g.step()
            if rng.randrange(10) == 0:
                g.call()
            if slots and rng.randrange(16) == 0:
                g.slot()
            if rng.randrange(24) == 0:
                g.lanes()
            if buffers and rng.randrange(20) == 0:
                g.fetch(rng.choice(buffers), result)
            if result in BUFFERS and rng.randrange(8) == 0:
                # Later stores replace this one on every path.
                f = rng.randrange(len(FIELDS[result]))
                g.fill(b.roles["result"], [FIELDS[result][f]], 8 * f)
        if inner:
            for _ in range(rng.randrange(3)):
                g.inline(inner)
        for t, v in live:
            if t == BOOL:
                g.push(t, "apply", "xor", v, g.value(t))
            elif t in INTEGERS:
                g.push(t, "apply", rng.choice(("add", "xor", "sub")), v, g.value(t))
            elif t in LARGE:
                g.push(FIELDS[t][1], "word", v, 1)
            elif t in SMALL:
                g.push(F64, "unpack", t, v, exact=True)
            elif t in VECTORS:
                g.push(t, "map", t, "sub", v, g.value(t))
            else:
                g.push(t, "float", rng.choice(FLOAT), v, g.value(t))
        if i == stages - 1 and result in BUFFERS:
            p = b.roles["result"]
            if rng.randrange(4) or not g.fetch(result, result):
                g.fill(p, FIELDS[result])
            b.exit = ("return", p)
            continue
        if i == stages - 1:
            # The compiler turns a returned call into a tail call where it fits.
            b.exit = ("return", g.value(result) if rng.randrange(4) else g.call(result))
            continue
        if rng.randrange(4) == 0:
            # The remaining count bounds every cycle through any back edge.
            one = b.push("const", I64, 1)
            left = b.push("apply", "sub", b.roles["count"], one)
            target = rng.randint(0, i)
            back = g.edge(target, blocks[target], left)
            on = g.edge(i + 1, blocks[i + 1])
            b.exit = ("branch", b.push("apply", "ltu", one, b.roles["count"]), back, on)
            continue
        choice = rng.randrange(5)
        if choice == 0:
            b.exit = ("jump", g.edge(i + 1, blocks[i + 1]))
            continue
        if choice == 4:
            # Runs of neighbors, lone keys and both ends of the range.
            w = rng.choice((I32, I64))
            sign = rng.randrange(2)
            low = 0 if sign or w == I64 else -(1 << 31)
            start = rng.randrange(-3, 4) if not sign else rng.randrange(5)
            keys = [start + n for n in range(rng.randrange(6))] + [7, 9, low, low + (1 << 31) - 1]
            keys = rng.sample(sorted(set(keys)), rng.randint(1, len(set(keys))))
            shared = [g.edge(t, blocks[t]) for t in (rng.randint(i + 1, stages - 1) for _ in range(3))]
            selector = g.value(w)
            if rng.randrange(2):
                small = b.push("apply", "and", selector, b.push("const", w, 7))
                selector = b.push("apply", "sub", small, b.push("const", w, 0 if sign else 3))
            b.exit = ("switch", selector, sign, g.edge(i + 1, blocks[i + 1]),
                      *((key, rng.choice(shared)) for key in keys))
            continue
        other = rng.randint(i + 1, stages - 1)
        yes = g.edge(i + 1, blocks[i + 1])
        no = g.edge(other, blocks[other])
        if choice == 1:
            b.exit = ("branch", g.flag(), yes, no)
            continue
        # End on a complete check so targets can branch on hardware flags.
        if traps and rng.randrange(3):
            at = rng.randrange(len(traps))
            no = g.edge(stages + at, traps[at])
        w = rng.choice([t for t in types if t in INTEGERS])
        low, bad = g.checked(w, rng.choice("sssu"), rng.choice(("add", "sub", "mul")))
        for dest, args in (yes, no):
            block = (blocks + traps)[dest]
            spots = [k for k, t in enumerate(block.params)
                     if t == w and k not in block.roles.values()]
            if spots and rng.randrange(2):
                args[rng.choice(spots)] = low
        for _ in range(rng.randrange(3)):
            b.push("const", I64, literal(rng, I64))
        b.exit = ("branch", bad, no, yes)
    blocks += traps
    order = list(range(1, len(blocks)))
    if rng.randrange(2):
        rng.shuffle(order)
    order.insert(0, 0)
    place = {old: new for new, old in enumerate(order)}

    for b in blocks:
        b.exit = map_exit(b.exit, lambda v: v, lambda e: (place[e[0]], e[1]))
    return Case([blocks[i] for i in order], result, inner=inner)


def inputs(case, seed, run):
    """Entry values, shared memory and the caller's rounding mode."""
    if case.vectors:
        return case.vectors[run]
    rng = random.Random(seed * 65537 + run)
    args = []
    roles = {v: k for k, v in case.blocks[0].roles.items()}
    for i, t in enumerate(case.blocks[0].params):
        role = roles.get(i)
        if role:
            args.append({"base": DATA, "callback": CALLBACK, "count": 1 + run % 4,
                         "result": RESULT}[role])
        elif t == I128:
            args.append(unsigned(literal(rng, I64), 64) | unsigned(literal(rng, I64), 64) << 64)
        elif t in FIELDS:
            args.append(tuple(unsigned(literal(rng, f), BITS[f]) for f in FIELDS[t]))
        else:
            args.append(unsigned(literal(rng, t), BITS[t]))
    memory = bytearray(rng.randbytes(WORDS))
    # Plant exact floats and integers alongside the random patterns.
    for at in range(0, WORDS, 16):
        if rng.randrange(2):
            struct.pack_into("<d", memory, at, rng.choice(DOUBLES))
    memory += bytes(rng.randrange(2) for _ in range(SHARED - WORDS))
    mode = rng.choice(MODES) if run % 2 else "nearest"
    return args, bytes(memory), mode


def in_signatures(case):
    """Types of the parameters and results of the function and its calls."""
    found = {case.result, *case.blocks[0].params}
    bodies = [case]
    if case.inner and any(node[0] == "inline" for b in case.blocks for node in b.nodes):
        bodies.append(case.inner)
    for node in (node for body in bodies for b in body.blocks for node in b.nodes):
        if node[0] == "call":
            found.update(node[3], [node[4]])
    return found


def checked_join(w, sign, op, traps):
    """A checked operation whose two outcomes meet, or trap, under pressure.

    Forty values stay live across the check. Each arm passes them to the join
    in a different order, and the join calls out before it reads them.
    """
    entry = Block([I64, I64, w, w], roles={"base": 0, "callback": 1})
    g = Builder(random.Random(0), entry, (w, I64))
    live = [entry.push("apply", "add", v, entry.push("const", w, 3 * i + 1))
            for i, v in enumerate((2, 3) * 20)]
    g.pool[w] = [2]
    g.value = lambda t, order=iter((2, 3)): next(order)
    low, bad = g.checked(w, sign, op)
    # A frontend may prepare its diagnostics before the branch.
    reason, site = (entry.push("const", I64, n) for n in (7, 42))
    join = Block([I64, I64, *[w] * 41])
    words = [*range(2, 43)]
    got = join.push("call", 1, (words[0], words[7], 0, words[40]), (w, w, I64, w), w, -1)
    for i, v in enumerate(words):
        mixed = join.push("apply", "mul", got, join.push("const", w, 31))
        got = join.push("apply", "sub", mixed, v)
        if i % 8 == 0:
            join.push("store", 0, i // 8 * 16, got)
    join.exit = ("return", got)
    good = (1, [0, 1, low, *live])
    if traps:
        # The report runs first. Its memory effect must precede the trap.
        fail = Block([I64, I64, I64, I64, w])
        fail.push("store", 0, 32, 4)
        fail.push("call", 1, (2, 3), (I64, I64), VOID, -1)
        fail.exit = ("trap", 2, 3)
        failed = (2, [0, 1, reason, site, low])
        blocks = [entry, join, fail]
    else:
        failed = (1, [0, 1, live[5], *live[7:], low, *live[:6]])
        blocks = [entry, join]
    entry.exit = ("branch", bad, failed, good)
    top, n = 1 << (BITS[w] - 1), BITS[w]
    edges = (0, 1, 3, top - 1, top, -1, 1 << n // 2)
    vectors = []
    for x in edges:
        for y in edges:
            vectors.append(([DATA, CALLBACK, unsigned(x, n), unsigned(y, n)], bytes(SHARED), "nearest"))
    return Case(blocks, w, vectors)


def framed(size):
    """Spills, a private object of the given size and outgoing stack arguments."""
    b = Block([I64, I64, I64, F64, I128], roles={"base": 0, "callback": 1})
    ints = [b.push("apply", "add", 2, b.push("const", I64, 3 * i + 1)) for i in range(34)]
    reals = [b.push("float", "add", 3, b.push("const", F64, bits(i / 4, 64))) for i in range(34)]
    wide = [b.push("apply", "xor", 4, b.push("wide", i, 7 * i)) for i in range(4)]
    p = b.push("slot", size, 16)
    last = size - 8
    b.push("store", p, 0, 2)
    b.push("store", p, last, ints[1])
    params = (I64,) * 9 + (F64,) * 10 + (I128,)
    got = b.push("call", 1, (*ints[:9], *reals[:10], wide[0]), params, I64, -1)
    for at in (0, last):
        got = b.push("apply", "xor", got, b.push("load", I64, p, at))
    for i, v in enumerate(ints):
        got = b.push("apply", "add", b.push("apply", "mul", got, b.push("const", I64, 31)), v)
        if i % 8 == 0:
            b.push("store", 0, i, got)
    total = reals[0]
    for v in reals[1:]:
        total = b.push("float", "add", total, v)
    b.push("store", 0, 64, total)
    for i, v in enumerate(wide):
        b.push("store", 0, 80 + 16 * i, v)
    b.exit = ("return", got)
    inputs = [DATA, CALLBACK, 0x123456789abcdef, bits(1.5, 64), 3 << 100 | 5]
    return Case([b], I64, [(inputs, bytes(SHARED), "nearest")])


def spilled(count):
    """Integers and floats that all stay live across a call, in many slots."""
    b = Block([I64, I64, I64, F64], roles={"base": 0, "callback": 1})
    ints = [b.push("apply", "add", 2, b.push("const", I64, 3 * i + 1)) for i in range(count)]
    reals = [b.push("float", "add", 3, b.push("const", F64, bits(i / 4, 64))) for i in range(40)]
    got = b.push("call", 1, (2, 3), (I64, F64), I64, -1)
    for v in ints:
        got = b.push("apply", "sub", b.push("apply", "rotl", got, b.push("const", I64, 5)), v)
    total = reals[0]
    for v in reals[1:]:
        total = b.push("float", "add", total, v)
    b.push("store", 0, 0, total)
    b.exit = ("return", got)
    inputs = [DATA, CALLBACK, 0x123456789abcdef, bits(1.5, 64)]
    return Case([b], I64, [(inputs, bytes(SHARED), "nearest")])


def rolling(t, count):
    """Floats that change places around a loop with a call in each round."""
    w = I64, I64, I64
    head = Block([*w, t], roles={"base": 0, "callback": 1})
    few = head.push("apply", "ltu", 2, head.push("const", I64, 1))
    values = [head.push("float", "add", 3, head.push("const", t, signed(bits(i / 2, BITS[t]), BITS[t])))
              for i in range(count)]
    head.exit = ("branch", few, (1, [3]), (2, [0, 1, 2, *values]))
    early = Block([t])
    early.exit = ("return", 0)
    body = Block([*w, *[t] * count])
    got = body.push("call", 1, (0, 3), (I64, t), t, -1)
    less = body.push("apply", "sub", 2, body.push("const", I64, 1))
    body.push("store", 0, 64, 3 + count - 1)
    total = body.push("float", "sub", got, 4)
    row = [*range(4, 3 + count), total]
    again = body.push("apply", "ne", less, body.push("const", I64, 0))
    body.exit = ("branch", again, (2, [0, 1, less, *row]), (3, row))
    done = Block([t] * count)
    total = 0
    for v in range(1, count):
        total = done.push("float", "sub", total, v)
    done.exit = ("return", total)
    vectors = [([DATA, CALLBACK, n, bits(1.5, BITS[t])], bytes(SHARED), "nearest") for n in (0, count + 1)]
    return Case([head, early, body, done], t, vectors)


def scratch(kind, op, first=4):
    """A function without calls whose inputs outlive an operation on fixed registers."""
    b = Block([I64] * 6)
    if kind == "unary":
        value = b.push(kind, op, b.push("apply", "add", 0, 3))
    else:
        value = b.push(kind, op, first, first + 1)
    for v in range(6):
        value = b.push("apply", "xor" if v % 2 else "add", value, v)
    b.exit = ("return", value)
    vectors = [(list(row), bytes(SHARED), "nearest") for row in ((3, 5, 7, 11, 1 << 62, 13), ((1 << 64) - 1, 0, 1, 2, 9, 0))]
    return Case([b], I64, vectors)


def strided(seed):
    """A loop of one block that loads at sums and products of its counter."""
    rng = random.Random(seed)
    # Values that fit the shared data, and one of any size that no address uses.
    stride, offset, rounds = rng.randrange(1, 5), rng.randrange(4), rng.randrange(1, 5)
    wild = rng.getrandbits(64)
    step, first = rng.choice(((1, 0), (2, 1), (-1, 4), (stride, 0)))
    entry = Block([I64] * 5, roles={"base": 0})
    start = entry.push("const", I64, first)
    entry.exit = ("branch", entry.push("apply", "gts", 3, entry.push("const", I64, 0)),
                  (1, [0, 1, 2, 3, 4, start, 1]), (2, [1]))
    # Base, stride, offset, rounds left, wild, counter and total.
    body = Block([I64] * 7)
    values = [DATA, stride, offset, rounds, wild, first, 0]

    def literal(n):
        return body.push("const", I64, n), lambda k: n

    def value(at):
        return at, lambda k: k if at == 5 else values[at]

    def both(op, x, y):
        act = {"add": lambda a, b: a + b, "sub": lambda a, b: a - b, "mul": lambda a, b: a * b,
               "shl": lambda a, b: a << b}[op]
        return body.push("apply", op, x[0], y[0]), lambda k: act(x[1](k), y[1](k))

    def index(any_size):
        x = value(5)
        for _ in range(rng.randrange(1, 4)):
            sizes = (value(1), literal(3), *([value(4)] if any_size else []))
            other = rng.choice((value(1), value(2), literal(rng.randrange(3))))
            x = rng.choice((lambda: both("mul", x, rng.choice(sizes)), lambda: both("add", x, other),
                            lambda: both("add", other, x), lambda: both("sub", x, other)))()
        return x

    counters = [first + step * i for i in range(rounds)]
    total = 6
    shared = None
    for _ in range(4):
        x = shared if shared and rng.randrange(3) == 0 else index(False)
        scaled = both("mul", x, literal(8)) if rng.randrange(2) else both("shl", x, literal(3))
        at = both("add", *rng.sample((value(0), scaled), 2))
        if all(0 <= scaled[1](k) <= WORDS - 16 for k in counters):
            shared = x
            got = body.push("load", I64, at[0], rng.choice((0, 8)))
            total = body.push("apply", "xor", body.push("apply", "mul", total, literal(31)[0]), got)
    if rng.randrange(2):
        total = body.push("apply", "sub", total, index(True)[0])
    after = body.push("apply", "sub" if step < 0 else "add", 5,
                      1 if step == stride and step > 2 else literal(abs(step))[0])
    left = body.push("apply", "sub", 3, body.push("const", I64, 1))
    if rng.randrange(2):
        total = body.push("apply", "add", total, 5)
    again = body.push("apply", "ne", left, body.push("const", I64, 0))
    body.exit = ("branch", again, (1, [0, 1, 2, left, 4, after, total]), (2, [total]))
    done = Block([I64])
    done.exit = ("return", 0)
    memory = bytes(rng.randbytes(WORDS)) + bytes(SHARED - WORDS)
    return Case([entry, body, done], I64,
                [([DATA, stride, offset, n, wild], memory, "nearest") for n in (rounds, 0)])


def distant(count, taken):
    """A loop whose branches cross a block of stores that never runs."""
    entry = Block([I64, I64, I32], roles={"base": 0})
    entry.exit = ("jump", (1, [0, 1, 2]))
    head = Block([I64, I64, I32])
    left = head.push("apply", "sub", 1, head.push("const", I64, 1))
    over, into = (3, [0, left, 2]), (2, [0, left, 2])
    head.exit = ("branch", 2, over, into) if taken else ("branch", 2, into, over)
    skipped = Block([I64, I64, I32])
    for i in range(count):
        skipped.push("store", 0, i % 16 * 8, 1)
    skipped.exit = ("jump", (3, [0, 1, 2]))
    latch = Block([I64, I64, I32])
    latch.push("store", 0, 128, latch.push("apply", "add", 1, latch.push("load", I64, 0, 128)))
    latch.exit = ("branch", latch.push("apply", "ne", 1, latch.push("const", I64, 0)),
                  (1, [0, 1, 2]), (4, [1]))
    done = Block([I64])
    done.exit = ("return", 0)
    return Case([entry, head, skipped, latch, done], I64,
                [([DATA, 3, int(taken)], bytes(SHARED), "nearest")])


def packed(t, op):
    """Floats that stay live across a packed operation, after an integer block."""
    entry = Block([I64, I64], roles={"base": 0})
    entry.exit = ("jump", (1, [0, entry.push("apply", "add", 1, 1)]))
    b = Block([I64, I64])
    reals = [b.push("load", F64, 0, 8 * i) for i in range(12)]
    vector = b.push("cast", t, b.push("words", 1, 1))
    b.push("store", 0, 128, b.push("map", t, op, vector, vector))
    total = reals[0]
    for v in reals[1:]:
        total = b.push("float", "add", total, v)
    b.exit = ("return", total)
    memory = b"".join(bits(i + .5, 64).to_bytes(8, "little") for i in range(12))
    return Case([entry, b], F64, [([DATA, 0x3000000040000001], memory.ljust(SHARED, b"\0"), "nearest")])


def returned(t, forward):
    """A large struct built from arguments in one block, or by a callee."""
    kinds = FIELDS[t]
    b = Block([I64, I64, *kinds], roles={"result": 0, "callback": 1})
    if forward:
        b.push("call", 1, (0, *range(2, len(b.params))), (I64, *kinds), t, -1)
    else:
        for i in reversed(range(len(kinds))):
            b.push("store", 0, 8 * i, 2 + i)
    b.exit = ("return", 0)
    fields = [bits(i + .5, 64) for i in range(len(kinds))]
    return Case([b], t, [([RESULT, CALLBACK, *fields], bytes(SHARED), "nearest")])


def crossed(t):
    """Words of two results that change places on the way to a call and a return."""
    kinds = FIELDS[t]
    swap = kinds[0] == kinds[1]
    b = Block([I64, I64, *kinds], roles={"base": 0, "callback": 1})
    first = b.push("call", 1, (0, 2, 3), (I64, *kinds), t, -1)
    second = b.push("call", 1, (0, 3, 2), (I64, *reversed(kinds)), t, -1)
    rows = [[b.push("word", v, i) for i in (1, 0)][::-1] for v in (first, second)]
    (a, c), (d, e) = rows
    if swap:
        d, e = e, d
    last = b.push("call", 1, (0, d, e), (I64, *kinds), t, -1)
    x, y = b.push("word", last, 0), b.push("word", last, 1)
    if swap:
        x, y = y, x
    b.push("store", 0, 64, a)
    b.push("store", 0, 72, c)
    b.exit = ("return", b.push("words", x, y))
    fields = [bits(i + .5, 64) for i in range(2)]
    return Case([b], t, [([DATA, CALLBACK, *fields], bytes(SHARED), "nearest")])


# Total frames around 2 KiB, 4 KiB and 32 KiB: immediate limits and the stack probe.
FRAMES = (*range(16, 144, 16), *range(1400, 2080, 16), *range(3400, 4128, 16), *range(32000, 32800, 16))
# Slots at 128, 2048 and 32760 bytes, the limits of x86-64, RV64 and AArch64.
SPILLS = (*range(1, 24), *range(200, 260), *range(4075, 4096, 3))


def early(loops, joins):
    """Return early, or keep integers and a float across calls."""
    w = I64, I64, I64, F64
    head = Block([*w], roles={"base": 0, "callback": 1})
    few = head.push("apply", "ltu", 2, head.push("const", I64, 2))
    head.exit = ("branch", few, (1, [2]), (2, [0, 1, 2, 3]))
    leaf = Block([I64])
    leaf.exit = ("jump", (4, [0])) if joins else ("return", 0)
    setup = Block([*w])
    setup.exit = ("jump", (3, [0, 1, 2, 3]))
    body = Block([*w])
    less = body.push("apply", "sub", 2, body.push("const", I64, 1))
    got = body.push("call", 1, (0, less), (I64, I64), I64, -1)
    real = body.push("float", "add", 3, 3)
    body.push("store", 0, 64, real)
    body.push("store", 0, 72, got)
    done = (4, [got])
    again = body.push("apply", "ltu", body.push("const", I64, 1), less)
    body.exit = ("branch", again, (3, [0, 1, less, real]), done) if loops else ("jump", done)
    last = Block([I64])
    last.exit = ("return", last.push("apply", "xor", 0, last.push("const", I64, 3)))
    vectors = [([DATA, CALLBACK, n, bits(1.5, 64)], bytes(SHARED), "nearest") for n in (0, 4)]
    return Case([head, leaf, setup, body, last], I64, vectors)


def literal_counts(w, op):
    """Shift by constants whose low bits select the count, including the minimum."""
    b = Block([I64, w])
    counts = (signed(1 << BITS[w] - 1, BITS[w]), signed((1 << BITS[w] - 1) - 1, BITS[w]), -1, 0, 1, BITS[w] + 7)
    for i, n in enumerate(counts):
        b.push("store", 0, i * 8, b.push("apply", op, 1, b.push("const", w, n)))
    b.exit = ("return", 1)
    values = (unsigned(0x8123456789abcdef, BITS[w]), 1)
    return Case([b], w, [([DATA, x], bytes(SHARED), "nearest") for x in values])


def fixed():
    """Named deterministic cases. Every listed input runs on each target."""
    # High payload bits must not turn a zero divisor into a nonzero one.
    for op in ("divu", "remu"):
        for raw in (1 << 32, -(1 << 32), (1 << 32) + 3):
            b = Block([I32])
            mask = b.push("const", I32, 255)
            x = b.push("apply", "and", 0, mask) if op == "divu" else 0
            value = b.push("apply", op, x, b.push("const", I32, raw))
            b.exit = ("return", b.push("apply", "and", value, mask))
            vectors = [([n], bytes(SHARED), "nearest") for n in (0, 0x1234, 0xffffffff)]
            yield f"{op} masked I32 divisor {raw}", Case([b], I32, vectors)
    for w in INTEGERS:
        for sign in "su":
            for op in ("add", "sub", "mul"):
                for traps in (False, True):
                    name = f"{op} {NAMES[w]} {sign} {'trap' if traps else 'join'}"
                    yield name, checked_join(w, sign, op, traps)
    for w in (I32, I64):
        for op in ("shl", "shrs", "shru", "rotl", "rotr"):
            yield f"{op} {NAMES[w]} by constants", literal_counts(w, op)
    # An opaque struct keeps its register file when an address is folded.
    for t in SMALL:
        b = Block([I64, I64, t, F64])
        total = b.push("float", "add", 3, 3)
        for shift in (0, 3):
            at = b.push("apply", "shl", 1, b.push("const", I64, shift)) if shift else 1
            b.push("store", b.push("apply", "add", 0, at), 32, 2)
            at = b.push("apply", "shl", 1, b.push("const", I64, shift)) if shift else 1
            got = b.push("load", t, b.push("apply", "add", 0, at), 32)
            b.push("store", 0, 128 + shift * 8, got)
        b.push("store", 0, 160, total)
        b.exit = ("return", got)
        fields = tuple(unsigned(n, 32) for n in (-5, 0x40490fdb))
        yield f"indexed {NAMES[t]}", Case([b], t, [([DATA, 8, fields, bits(2.5, 64)], bytes(SHARED), "nearest")])
    for loops in (False, True):
        for joins in (False, True):
            yield f"early return, loops {loops}, joins {joins}", early(loops, joins)
    for t in VECTORS:
        yield f"floats across {NAMES[t]}", packed(t, "add")
    for t in LARGE:
        yield f"cross {NAMES[t]}", crossed(t)
    for t in BUFFERS:
        yield f"build {NAMES[t]}", returned(t, False)
        yield f"forward {NAMES[t]}", returned(t, True)
    for size in FRAMES:
        yield f"frame {size}", framed(size)
    for count in SPILLS:
        yield f"spill {count}", spilled(count)
    # AArch64 preserves 8 floating registers and RV64 12.
    for t in FLOATS:
        for count in (2, 6, 20):
            yield f"roll {count} {NAMES[t]}", rolling(t, count)
    for op in ("divs", "divu", "rems", "remu", "mulhs", "mulhu"):
        for first in (0, 2, 4):
            yield f"scratch {op} of {first}", scratch("apply", op, first)
    yield "scratch popcount", scratch("unary", "popcount")
    # Only the outer call can take the place of this function.
    b = Block([I64, I64])
    b.exit = ("return", b.push("call", 1, (b.push("call", 1, (0,), (I64,), I64, -1), 0), (I64, I64), I64, -1))
    yield "call with the result of a call", Case([b], I64, [([DATA, CALLBACK], bytes(SHARED), "nearest")])
    for seed in range(40):
        yield f"strides {seed}", strided(seed)
    # The unnamed arguments of both calls may share the same words of the frame.
    b = Block([I64, I64, I32, I32])
    inner = b.push("call", 1, (2, 3), (I32, I32), I64, 1)
    outer = b.push("call", 1, (inner, 2, 3), (I64, I32, I32), I64, 1)
    b.exit = ("return", outer)
    yield "variadic argument", Case([b], I64, [([DATA, CALLBACK, 5, 7], bytes(SHARED), "nearest")])
    # RV64 conditional branches reach 4 KiB. A store takes one 4-byte instruction.
    for count in range(1000, 1032):
        for taken in (True, False):
            yield f"branch over {count} stores", distant(count, taken)
    # Each operation rounds 1 or -1 away from or toward its neighbor.
    for t in FLOATS:
        tiny = bits(2. ** (-30 if t == F32 else -60), BITS[t])
        b = Block([t, t])
        total = b.push("float", "add", 0, 1)
        third = b.push("float", "div", total, b.push("const", t, signed(bits(3., BITS[t]), BITS[t])))
        b.exit = ("return", b.push("float", "sub", third, b.push("unary", "sqrt", 1)))
        vectors = [([bits(x, BITS[t]), tiny], bytes(SHARED), mode) for x in (1., -1.) for mode in MODES]
        yield f"rounding {NAMES[t]}", Case([b], t, vectors)
