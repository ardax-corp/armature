"""Seeded integer IR fixtures. Parameters 2 and 3 are memory and callback pointers."""
from dataclasses import dataclass, field
import random

OPS = "const add sub mul and or xor eq lts ltu trunc zext sext load store call ne les leu gts gtu ges geu shl shrs shru rotl rotr divs divu rems remu mulhs mulhu swap clz ctz popcount".split()
COMPARISONS = OPS[7:10] + OPS[16:23]
SHIFTS = OPS[23:28]
DIVISIONS = OPS[28:32]
HIGH_PRODUCTS = OPS[32:34]
UNARY = OPS[34:38]
MASK = (1 << 64) - 1
DATA, CALLBACK = 0x30000, 0x40000


@dataclass
class Block:
    params: int
    nodes: list = field(default_factory=list)
    # value is the return ID or branch condition, ignored for a jump.
    value: int = 0
    edges: list = field(default_factory=list)

    def push(self, op, width, *args):
        self.nodes.append((op, width, args))
        return self.params + len(self.nodes) - 1

    def width(self, i):
        return 64 if i < self.params else self.nodes[i - self.params][1]


def encode(blocks):
    tokens = [len(blocks)]
    for b in blocks:
        tokens.extend([b.params, len(b.nodes)])
        for op, w, args in b.nodes:
            tokens.extend([OPS.index(op), w, len(args), *args])
        tokens.append(len(b.edges))
        if len(b.edges) != 1:
            tokens.append(b.value)
        for dest, args in b.edges:
            tokens.extend([dest, len(args), *args])
    return " ".join(map(str, tokens))


def expression(rng, b, pressure):
    # Keep an unpredictable set of values live across calls and memory effects.
    ids = {64: [0, 1, *range(5, b.params)], 32: [b.push("trunc", 32, 0)]}
    live = []
    for _ in range(pressure):
        c = b.push("const", 64, rng.randrange(-(1 << 62), 1 << 62))
        v = b.push(rng.choice(["add", "sub", "xor"]), 64, rng.choice(ids[64]), c)
        ids[64].append(v)
        live.append(v)
    for _ in range(rng.randint(8, 24)):
        w = rng.choice([32, 64])
        x = rng.choice(ids[w])
        y = rng.choice(ids[w]) if rng.randrange(3) else x
        op = rng.choice(OPS[1:7] + COMPARISONS + SHIFTS + DIVISIONS + HIGH_PRODUCTS + UNARY + ["convert", "store", "load", "const"])
        if op == "convert":
            op = "trunc" if w == 64 else rng.choice(["sext", "zext"])
            w = 96 - w
            v = b.push(op, w, x)
        elif op == "store" or op in UNARY:
            v = b.push(op, w, x)
        elif op == "load":
            v = b.push(op, w)
        elif op == "const":
            v = b.push(op, w, rng.choice([-2147483648, -1, 0, 1, 65535, 2147483647]))
        else:
            if op in COMPARISONS:
                w = 32
            v = b.push(op, w, x, y)
        ids[w].append(v)
    acc = b.push("load", 64)
    if rng.randrange(3):
        args = rng.choices(ids[64], k=10)
        args[-1] = args[0]
        acc = b.push("call", 64, *args)
    # Include the latest narrow value, even if it is a comparison.
    narrow = b.push(rng.choice(["sext", "zext"]), 64, ids[32][-1])
    live.extend([narrow, ids[64][-1], 0, 1])
    rng.shuffle(live)
    for v in live:
        acc = b.push(rng.choice(["add", "xor", "sub"]), 64, acc, v)
    b.push("const", 32, 99)  # intentionally unused
    return acc


def generate(seed):
    rng = random.Random(seed)
    first = Block(5)
    result = expression(rng, first, rng.choice([0, 3, 10, 22, 33]))
    if seed % 3 == 0:
        first.value = result
        return [first]
    width = rng.choice([5, 6, 8, 9, 15, 23])
    extras = [first.push("add", 64, result, first.push("const", 64, i))
              for i in range(width - 5)]
    first.edges = [(1, [1, result, 2, 3, 4, *extras])]
    blocks = [first]
    stages = rng.randint(1, 3)
    for i in range(stages):
        b = Block(width)
        blocks.append(b)
        v = expression(rng, b, rng.choice([0, 2, 8]))
        order = list(range(5, width))
        rng.shuffle(order)
        if order and rng.randrange(2):
            order[0] = 1
        forward = (i + 2, [1, v, 2, 3, 4, *order])
        if i == 0 and seed % 3 == 2:
            one = b.push("const", 64, 1)
            n = b.push("sub", 64, 4, one)
            b.value = b.push("ltu", 32, one, 4)
            back = (1, [v, 0, 2, 3, n, *reversed(order)])
            b.edges = [back, forward]
        else:
            b.value = b.push(rng.choice(COMPARISONS), 32, v, 1)
            dest = rng.randint(i + 2, stages + 1)
            b.edges = [forward, (dest, [v, v, 2, 3, 4, *range(5, width)])]
    last = Block(width)
    blocks.append(last)
    acc = last.push("sub", 64, 0, 1)
    for i in range(5, width):
        acc = last.push("mul", 64, acc, last.push("const", 64, 31))
        acc = last.push("add", 64, acc, i)
    last.value = acc
    # Deliberately move the exit ahead of loop and branch bodies. This
    # preserves the entry and edge payloads but exercises layout remapping.
    if seed % 2:
        blocks = [blocks[0], *reversed(blocks[1:])]
        for b in blocks:
            b.edges = [(len(blocks) - dest if dest else 0, args) for dest, args in b.edges]
    return blocks


def inputs(seed):
    rng = random.Random(seed ^ 0xC011)
    # All memory nodes target the same word. Vary the pointer and signed
    # displacement together to stress addressing with live registers.
    offsets = (0, -128, 128, -256, 256, -257, -2048, 2048, 32760, 32768,
               -65537, 65537, -2147483648, 2147483647)
    base = DATA - offsets[seed % len(offsets)]
    return ([rng.getrandbits(64), rng.getrandbits(64), base, CALLBACK, 1 + seed % 4],
            rng.getrandbits(64))


def combine(args):
    return sum((2 * i + 1) * a for i, a in enumerate(args)) & MASK


def signed(x, w):
    return x - (1 << w) if x >> (w - 1) else x


def interpret(blocks, args, memory):
    events = []
    dest = 0
    for _ in range(16):
        b = blocks[dest]
        values = list(args)
        for op, w, operands in b.nodes:
            if op == "const":
                v = operands[0]
            elif op == "load":
                v = memory
            elif op == "store":
                v = values[operands[0]]
                events.append(("store", w, v))
                memory = (memory & ~((1 << w) - 1)) | v
            elif op == "call":
                args = [values[i] for i in operands]
                events.append(("call", args))
                v = combine(args)
            elif op in UNARY:
                x = values[operands[0]]
                bits = f"{x:0{w}b}"
                v = {"swap": int.from_bytes(x.to_bytes(w // 8, "big"), "little"),
                     "clz": w - len(bits.lstrip("0")), "ctz": w - len(bits.rstrip("0")),
                     "popcount": bits.count("1")}[op]
            elif op in DIVISIONS:
                x, y = (values[i] for i in operands)
                if op.endswith("s"):
                    x, y = signed(x, w), signed(y, w)
                if y:
                    q, r = divmod(x, y)
                    if r and (x < 0) != (y < 0):
                        q += 1
                        r -= y
                else:
                    q, r = -1, x
                v = q if op.startswith("div") else r
            elif op in ("trunc", "sext", "zext"):
                v = values[operands[0]]
                if op == "sext":
                    v = signed(v, 32)
            else:
                x, y = (values[i] for i in operands)
                bits = b.width(operands[0])
                sx, sy = signed(x, bits), signed(y, bits)
                n = y % bits
                v = {"add": x + y, "sub": x - y, "mul": x * y, "and": x & y,
                     "or": x | y, "xor": x ^ y, "eq": x == y, "ltu": x < y,
                     "mulhs": (sx * sy) >> bits, "mulhu": (x * y) >> bits,
                     "shl": x << n, "shrs": sx >> n, "shru": x >> n,
                     "rotl": (x << n) | (x >> (bits - n)),
                     "rotr": (x >> n) | (x << (bits - n)),
                     "ne": x != y, "leu": x <= y, "gtu": x > y, "geu": x >= y,
                     "lts": sx < sy, "les": sx <= sy, "gts": sx > sy, "ges": sx >= sy}[op]
            values.append(v & ((1 << w) - 1))
        if not b.edges:
            return values[b.value], memory, events
        take = 0 if len(b.edges) == 1 or values[b.value] else 1
        dest, ids = b.edges[take]
        args = [values[i] for i in ids]
    raise ValueError("unbounded case")


def decode(text):
    """Read the same test-only format as compile.coil for reduced-case replay."""
    data = iter(map(int, text.split()))

    def ids():
        return [next(data) for _ in range(next(data))]

    blocks = []
    for _ in range(next(data)):
        b = Block(next(data))
        for _ in range(next(data)):
            b.push(OPS[next(data)], next(data), *ids())
        count = next(data)
        if count != 1:
            b.value = next(data)
        b.edges = [(next(data), ids()) for _ in range(count)]
        blocks.append(b)
    if next(data, None) is not None:
        raise ValueError("unexpected data at end of case")
    return blocks
