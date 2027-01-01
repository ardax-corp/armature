"""Check that a separately compiled tag release is justified by its provider."""
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def replace(data, old, new):
    assert data.count(old) == 1, old
    return data.replace(old, new)


def check(emitter, work):
    descriptor, = (work / "choice.imports").read_text().splitlines()
    label, signature = descriptor.split(",", 1)
    assert signature == "choice,i64+i64,i64,bool", descriptor
    caller = work / "chosen.cnmir"
    provider = work / "choice.cnmir"
    data = provider.read_bytes()
    declaration = ["--import-option", descriptor]
    proof = ["--option-bodies", provider]
    plain = ["--import-borrowed", descriptor]

    def emit(case, *flags, source=caller, names="chosen", valid=False):
        for mode in (("--coil-unwind", "product_bail"), ("--coil-rc",), ("report", "--coil-rc")):
            args = [emitter, "x86_64", names, source, *mode, *flags]
            run = subprocess.run(args, capture_output=True)
            if valid:
                assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (case, mode, run.stderr)
            else:
                assert run.returncode > 0 and not run.stdout, (case, mode, run.stderr)

    emit("original", *declaration, *proof, valid=True)
    emit("unverified pair", *plain)
    emit("no proof", *declaration)
    emit("no declaration", *proof)
    emit("proof without option binding", *plain, *proof)
    emit("duplicate proof", *declaration, *proof, *proof)
    emit("duplicate declaration", *declaration, *declaration, *proof)
    emit("also borrowed", *declaration, *plain, *proof)
    emit("wrong label", "--import-option", f"{int(label) + 100},{signature}", *proof)
    for result in ("i64", "i64+bool", "bool+i64", "i64+f64", "i64+i64+i64"):
        emit(result, "--import-option", f"{label},choice,{result},i64,bool", *proof)
    for params in ("ref,bool", "i64,i64", "bool,i64", "i64"):
        emit(params, "--import-option", f"{label},choice,i64+i64,{params}", *proof)

    def reject_body(case, body):
        path = work / "bad-choice.cnmir"
        path.write_bytes(body)
        emit(case, *declaration, "--option-bodies", path)

    reject_body("empty", b"")
    reject_body("truncated", data[:-1])
    reject_body("trailing bytes", data + b"\0")
    reject_body("wrong body", caller.read_bytes())
    # The body ID precedes the entry label. Only the entry label links
    # the proof to the call site.
    header = struct.pack("<I", 6) + b"choice"
    offset = data.index(header) + len(header) + 4
    assert struct.unpack_from("<I", data, offset)[0] == int(label)
    other = bytearray(data)
    struct.pack_into("<I", other, offset, int(label) + 100)
    reject_body("provider label", other)
    reject_body("provider name", data.replace(header, header[:-6] + b"select"))

    # Both return paths must prove the tag, even if the other is valid.
    for value, dst in ((1, 3), (0, 4)):
        reject_body(f"bad tag {value}", replace(data, struct.pack("<BQI", 0, value, dst),
                                               struct.pack("<BQI", 0, 8, dst)))
    some = struct.pack("<BBIBII", 2, 1, 0, 1, 3, 0)
    reject_body("parameter as tag", replace(data, some, struct.pack("<BBIBII", 2, 1, 0, 1, 0, 0)))

    # Produce a valid provider with a different signature but identical
    # native carriers. Return (1, 1) so the new borrowed parameter is unused.
    unused = replace(data, some, struct.pack("<BBIBII", 2, 1, 3, 1, 3, 0))
    params = struct.pack("<I6BIII", 6, 0, 2, 0, 0, 0, 0, 2, 0, 1)
    borrowed = struct.pack("<I6BIII", 6, 3, 2, 0, 0, 0, 0, 2, 0, 1)
    reject_body("provider takes a reference", replace(unused, params, borrowed))

    # A verified tag cannot authorize a release of the payload.
    source = work / "bad-chosen.cnmir"
    source.write_bytes(replace(caller.read_bytes(), struct.pack("<BIIB", 53, 8, 4, 0),
                               struct.pack("<BIIB", 53, 8, 3, 0)))
    emit("payload release", *declaration, *proof, source=source)

    # The complete proof must match the ordered declarations. Both providers
    # below are valid on their own and release their tags through real callers.
    with TemporaryDirectory(dir=work) as tmp:
        bodies = Path(tmp) / "providers.cnmir"
        consumers = Path(tmp) / "callers.cnmir"
        names, first, second = subprocess.check_output([
            "target/archive-build/debug/armature-select", "--option-bodies", bodies,
            work / "pairs.ccoil", "--closure", "chosen,read_or", consumers,
            "option:@choice", "option:@reading",
        ], text=True).splitlines()
        assert first == descriptor and second.split(",")[1] == "reading"
        reading = ["--import-option", second]
        both = ["--option-bodies", bodies]
        emit("both providers", *declaration, *reading, *both, source=consumers, names=names, valid=True)
        emit("reordered declarations", *reading, *declaration, *both, source=consumers, names=names)
        emit("missing second body", *declaration, *reading, *proof, source=consumers, names=names)
        emit("extra body", *declaration, *both)

    # A lane read returns two arbitrary words. Removing the retains leaves
    # the result signature intact but invalidates the caller's tag release.
    with TemporaryDirectory(dir=work) as tmp:
        bodies = Path(tmp) / "lane.cnmir"
        consumer = Path(tmp) / "choice_or.cnmir"
        names, lane = subprocess.check_output([
            "target/archive-build/debug/armature-select", "--option-bodies", bodies,
            work / "lanes.ccoil", "--closure", "choice_or", consumer, "option:@choice",
        ], text=True).splitlines()
        binding = ["--import-option", lane, "--option-bodies", bodies]
        emit("retained lane", *binding, source=consumer, names=names, valid=True)
        original = bodies.read_bytes()
        read = struct.pack("<B5I3Q", 45, 2, 3, 0, 0, 1, 0, 0, 0)
        payload = struct.pack("<BIIB", 52, 4, 2, 0)
        tag = struct.pack("<BIIB", 52, 5, 3, 0)
        full = struct.pack("<I", 3) + read + payload + tag
        for case, remaining in (("no retains", b""), ("payload only", payload), ("tag only", tag)):
            partial = struct.pack("<I", 2 if remaining else 1) + read + remaining
            bodies.write_bytes(replace(original, full, partial))
            emit(case, *binding, source=consumer, names=names)


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]))
