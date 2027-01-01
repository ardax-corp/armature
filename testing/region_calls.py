"""Check the region boundary, ownership transfers and unwind pad of assemble."""
from pathlib import Path
import struct
import subprocess
import sys


def words(*values):
    return struct.pack(f"<{len(values)}I", *values)


def name(value):
    return words(len(value)) + value


def replace(body, old, new):
    assert body.count(old) == 1, old
    return body.replace(old, new)


def mutations(body):
    # v2 is saved in home 0, copied to slot 0, then released. v3 is
    # transferred into slot 2. v4 (the parent) is the sole local allocation.
    field = struct.Struct("<B4I").pack
    rc = struct.Struct("<BIIB").pack
    home = struct.Struct("<B3I").pack
    copy = field(13, 6, 4, 2, 0)
    move = field(62, 8, 4, 3, 2)
    yield "move first child", replace(body, copy, field(62, 6, 4, 2, 0))
    yield "copy last child", replace(body, move, field(13, 8, 4, 3, 2))
    yield "wrong child", replace(body, move, field(62, 8, 4, 2, 2))
    yield "release moved child", replace(body, rc(53, 12, 2, 0), rc(53, 12, 3, 0))
    yield "wrong retain", replace(body, rc(52, 11, 4, 0), rc(52, 11, 2, 0))
    yield "wrong home", replace(body, home(34, 10, 0, 9), home(34, 10, 1, 9))
    yield "stale home", replace(body, home(34, 15, 0, 14), home(34, 15, 0, 9))
    yield "wrong pad", replace(body, name(b"assemble$pad"), name(b"child$pad"))
    yield "pad retain", replace(body, rc(53, 3, 2, 0), rc(52, 3, 2, 0))

    # Anchor the placement table to steady_calls and bound_words.
    tail = words(2, 2, 3, 0)
    for ids in ((), (2,), (3, 4), (4, 4)):
        yield f"placement {ids}", replace(body, words(1, 4) + tail, words(len(ids), *ids) + tail)


def check(emitter, work):
    data = (work / "calls.cnmir").read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"
    start = data.index(name(b"assemble$region"))
    middle = data.index(name(b"child$region"), start)
    end = data.index(name(b"held_value"), middle)
    prefix, parent, child, reader = data[:start], data[start:middle], data[middle:end], data[end:]
    selection = "assemble$region,child$region,held_value"

    def emit(label, payload, names=selection, valid=False, imports=(), defer=True):
        path = work / "variant.cnmir"
        path.write_bytes(payload)
        args = [emitter, "x86_64", names, path, "--coil-unwind", "product_bail"]
        if defer:
            args.extend(["--defer", "queue_cleanup"])
        for descriptor in imports:
            args.extend(["--import-region", descriptor])
        run = subprocess.run(args, capture_output=True)
        if valid:
            assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (label, run.stderr)
        else:
            assert run.returncode > 0 and not run.stdout, (label, run.stderr)

    # The branch selects v5 from block 1 or v7 from block 2. A value
    # from the other arm or an earlier live child is not its owner.
    branch = (work / "branch.cnmir").read_bytes()
    emit("conditional", branch, valid=True)
    phi = b"\x07\x03" + words(8, 2, 1, 5, 2, 7)
    for left, right in ((7, 5), (5, 5), (3, 7)):
        wrong = b"\x07\x03" + words(8, 2, 1, left, 2, right)
        emit(f"wrong merged owners {left}, {right}", replace(branch, phi, wrong))
    emit("move unmerged owner", replace(branch, b"\x3e" + words(13, 9, 8, 2),
                                       b"\x3e" + words(13, 9, 5, 2)))

    emit("original", data, valid=True)
    for label, forged in mutations(parent):
        emit(label, prefix + forged + child + reader)

    assert prefix.endswith(words(3))
    caller = prefix[:-4] + words(2) + parent + reader
    names = "assemble$region,held_value"
    emit("missing child", caller, names)

    # The compiler only exports the clones here. Recreate ordinary entries
    # by removing both suffixes and their placement sets, keeping labels,
    # calls and signatures intact. Verify the ordinary pair before mixing.
    heap_parent = replace(parent, name(b"assemble$region"), name(b"assemble"))
    heap_parent = replace(heap_parent, words(1, 4, 2, 2, 3, 0), words(0, 2, 2, 3, 0))
    heap_child = replace(child, name(b"child$region"), name(b"child"))
    tail = bytes(15) + words(0xffffffff)
    heap_child = replace(heap_child, words(1, 1) + tail, words(0) + tail)
    emit("ordinary pair", prefix + heap_parent + heap_child + reader, "assemble,child,held_value", True)
    emit("heap child", prefix + parent + heap_child + reader, "assemble$region,child,held_value")
    emit("region escape", prefix + heap_parent + child + reader, "assemble,child$region,held_value")

    # A binding names the entry label after the body ID. The runtime
    # context is implicit, so the child takes just one explicit integer.
    label = struct.unpack_from("<I", child, len(name(b"child$region")) + 4)[0]
    binding = f"{label},child$region,i64"
    emit("imported child", caller, names, valid=True, imports=[binding])
    emit("heap caller", prefix[:-4] + words(2) + heap_parent + reader,
         "assemble,held_value", imports=[binding])
    emit("without cleanup", caller, names, imports=[binding], defer=False)
    emit("existing child label", data, imports=[binding])
    emit("duplicate import label", caller, names, imports=[binding, f"{label},other$region,i64"])

    # Keep a valid import alongside the unused one. Otherwise, a missing
    # callee could mask an importer that silently accepts stray bindings.
    unused = f"{label + 100},unused$region,i64"
    emit("unused import", caller, names, imports=[binding, unused])
    for descriptor in (f"{label},child$region", f"{label},child$region,i64,i64",
                       f"{label},child$region,bool", f"{label},child$region,f64",
                       f"{label},child,i64", f"{label},child$region$words,i64"):
        emit(descriptor, caller, names, imports=[descriptor])
    # Out-of-range IDs must not wrap back onto the real child's label.
    for bad in ("-1", "4294967295", "not-a-label", label + 2**32, label - 2**32):
        emit(f"invalid label {bad}", caller, names, imports=[f"{bad},child$region,i64"])


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]))
