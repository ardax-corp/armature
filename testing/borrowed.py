"""Check borrowed call declarations against the pick caller's MIR types."""
from pathlib import Path
import subprocess
import sys


def check(emitter, work):
    descriptors = (work / "pick.imports").read_text().splitlines()
    assert len(descriptors) == 3, descriptors
    labels = {}
    for descriptor in descriptors:
        label, name, signature = descriptor.split(",", 2)
        assert signature == {
            "enabled": "bool,ref",
            "ordinate": "f64,ref",
            "element": "i64,ref,i64",
        }[name], descriptor
        labels[name] = int(label)
    assert len(labels) == len(set(labels.values())) == 3, labels

    def emit(case, imports, valid=False):
        args = [emitter, "x86_64", "pick", work / "pick.cnmir", "--coil-unwind", "product_bail"]
        for descriptor in imports:
            args.extend(["--import-borrowed", descriptor])
        run = subprocess.run(args, capture_output=True)
        if valid:
            assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (case, run.stderr)
        else:
            assert run.returncode > 0 and not run.stdout, (case, run.stderr)

    emit("original", descriptors, valid=True)
    label = labels["element"]
    others = [d for d in descriptors if d.split(",")[1] != "element"]
    emit("missing element", others)
    emit("duplicate descriptor", descriptors + [descriptors[0]])
    emit("duplicate label", descriptors + [f"{label},other,i64,ref,i64"])
    unused = max(labels.values()) + 100
    emit("unused import", descriptors + [f"{unused},unused,i64,ref,i64"])

    # Ref and i64 use the same machine register class. Only a source-level
    # contract check can reject a swapped or erased borrow in these cases.
    for signature in ("i64,i64,i64", "i64,i64,ref", "i64,ref,ref", "ref,ref,i64",
                      "i64,ref,bool", "i64,ref,f64", "bool,ref,i64", "f64,ref,i64",
                      "i64", "i64,ref", "i64,i64,ref,i64", "i64,ref,", "i64,ref,u64"):
        emit(signature, others + [f"{label},element,{signature}"])
    emit("missing result", others + [f"{label},element"])
    for symbol in ("", "pick", "enabled", "product_bail", "element$own", "element$region",
                   "element$words", "element$pad", "element\nother"):
        emit(f"invalid symbol {symbol!r}", others + [f"{label},{symbol},i64,ref,i64"])
    for bad in ("-1", "4294967295", "not-a-label", label + 2**32, label - 2**32):
        emit(f"invalid label {bad}", others + [f"{bad},element,i64,ref,i64"])


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]))
