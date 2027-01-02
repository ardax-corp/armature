"""The WebAssembly side of matrix.py: modules run in Node, one process for all."""
import json
from pathlib import Path
import selectors
import subprocess

from matrix_cases import (BOOL, CALLBACK, DATA, F32, F64, FIELDS, I32, I64, I128, VOID, has_nan,
                          reply, reply_value)

TYPES = {I32: ("i32",), BOOL: ("i32",), I64: ("i64",), I128: ("i64", "i64"),
         F32: ("f32",), F64: ("f64",), VOID: ()}
TIMEOUT = 30


def supported(case):
    """Structs and vectors have no single form here. tests/wasm.mjs covers them."""
    def plain(types):
        return not any(t in FIELDS for t in types)

    def node(n):
        if n[0] == "call":
            return plain((*n[3], n[4]))
        return n[0] not in ("pack", "unpack", "cast", "map", "words")

    while case:
        if not plain([case.result]) or not all(
                plain(b.params) and all(map(node, b.nodes)) for b in case.blocks):
            return False
        case = case.inner
    return True


def flat(types):
    return [x for t in types for x in TYPES[t]]


def words(t, v):
    """A value as decimal strings, one per WebAssembly value."""
    if t == VOID:
        return []
    return [str(v & (1 << 64) - 1), str(v >> 64)] if t == I128 else [str(v)]


def join(types, values):
    """Back to one interpreter value per type."""
    rest, out = iter(map(int, values)), []
    for t in types:
        v = next(rest)
        if t == I128:
            v |= next(rest) << 64
        elif t == BOOL and v > 1:
            raise ValueError("a Bool is neither zero nor one")
        out.append(has_nan(t, v))
    return out


class Wasm:
    """A machine whose registers, stack and saved state belong to the engine."""

    def __init__(self, target):
        self.target = target
        self.arch, *self.features = target.split("+")
        self.name = self.arch
        self.node = None

    def ask(self, request):
        if self.node is None:
            script = Path(__file__).with_suffix(".mjs")
            self.node = subprocess.Popen(
                ["node", "--no-warnings", "--experimental-wasm-type-reflection", script],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            self.ready = selectors.DefaultSelector()
            self.ready.register(self.node.stdout, selectors.EVENT_READ)
        self.node.stdin.write(json.dumps(request) + "\n")
        self.node.stdin.flush()
        # Nothing bounds the steps of a module, so a loop without an end stops here.
        line = self.node.stdout.readline() if self.ready.select(TIMEOUT) else ""
        if not line:
            self.close()
            raise ValueError("did not return")
        answer = json.loads(line)
        if "error" in answer:
            raise ValueError(answer["error"])
        return answer

    def close(self):
        if self.node:
            self.node.kill()
            self.node.communicate()
            self.node = None

    def load(self, path):
        """Each symbol names an export of the last module loaded."""
        return {name: name for name in self.ask({"load": str(path)}) if "_" in name}

    def execute(self, name, case, args, memory, calls):
        params = case.blocks[0].params
        request = {"name": name, "params": flat(params), "results": flat([case.result]),
                   "args": [w for t, v in zip(params, args) for w in words(t, v)],
                   "data": DATA, "memory": memory.hex(), "table": CALLBACK, "calls": []}
        for index, values, before, result, named in calls:
            types = [t for t, _ in values]
            n, touched = reply(index, values, before)
            call = {"index": index, "params": flat(types), "results": flat([result]),
                    "values": words(result, reply_value(n, result)), "touched": touched}
            if named >= 0:
                offset, tail = 0, []
                for t in types[named:]:
                    size = 4 if t == I32 else 8
                    offset = -(-offset // size) * size
                    tail.append({"type": TYPES[t][0], "offset": offset})
                    offset += size
                call |= {"params": [*flat(types[:named]), "i32"], "tail": tail}
            request["calls"].append(call)
        answer = self.ask(request)
        events = []
        for (index, values, _, result, named), got in zip(calls, answer["events"]):
            types = [t for t, _ in values]
            events.append((index, [*zip(types, join(types, got["args"]))],
                           bytes.fromhex(got["memory"]), result, named))
        kind, value = answer["outcome"]
        if kind == "return":
            value, = join([case.result], value)
        return (kind, value), bytes.fromhex(answer["memory"]), events
