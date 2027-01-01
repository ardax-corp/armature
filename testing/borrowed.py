"""Check borrowed scalar and pair declarations against the callers' MIR types."""
from pathlib import Path
import subprocess
import sys


def fixture(emitter, work, stem, names, expected):
    descriptors = (work / f"{stem}.imports").read_text().splitlines()
    assert len(descriptors) == len(expected), descriptors
    labels = {}
    for descriptor in descriptors:
        label, name, signature = descriptor.split(",", 2)
        assert signature == expected[name], descriptor
        labels[name] = int(label)
    assert len(labels) == len(set(labels.values())) == len(expected), labels

    def emit(case, imports, valid=False):
        args = [emitter, "x86_64", names, work / f"{stem}.cnmir", "--coil-unwind", "product_bail"]
        for descriptor in imports:
            args.extend(["--import-borrowed", descriptor])
        run = subprocess.run(args, capture_output=True)
        if valid:
            assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (case, run.stderr)
        else:
            assert run.returncode > 0 and not run.stdout, (case, run.stderr)

    emit(stem, descriptors, valid=True)
    return descriptors, labels, emit


def check(emitter, work):
    descriptors, labels, emit = fixture(emitter, work, "pick", "pick", {
        "enabled": "bool,ref",
        "ordinate": "f64,ref",
        "element": "i64,ref,i64",
    })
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
                      "i64", "i64,ref", "i64,i64,ref,i64", "i64,ref,", "i64,ref,u64",
                      "i64+i64,ref,i64"):
        emit(signature, others + [f"{label},element,{signature}"])
    emit("missing result", others + [f"{label},element"])
    for symbol in ("", "pick", "enabled", "product_bail", "element$own", "element$region",
                   "element$words", "element$pad", "element\nother"):
        emit(f"invalid symbol {symbol!r}", others + [f"{label},{symbol},i64,ref,i64"])
    for bad in ("-1", "4294967295", "not-a-label", label + 2**32, label - 2**32):
        emit(f"invalid label {bad}", others + [f"{bad},element,i64,ref,i64"])


def check_pairs(emitter, work):
    names = "flipped_words,point_sum,active_or"
    descriptors, labels, emit = fixture(emitter, work, "pairs", names, {
        "point_words": "i64+f64,ref",
        "both_scaled": "f64+f64,ref",
        "active_words": "i64+bool,ref",
    })
    # Boolean fields lower to the same machine words as integers. Neither
    # changing a field's type nor swapping the two fields may go unnoticed.
    for name, results in {
        "point_words": ("f64+i64", "bool+f64", "i64", "i64+ref"),
        "both_scaled": ("i64+f64", "f64+i64", "f64", "ref+f64"),
        "active_words": ("i64+i64", "bool+i64", "bool+bool", "i64", "i64+",
                         "+bool", "i64++bool", "i64+bool+", "i64+bool+i64", "i64+u64"),
    }.items():
        others = [d for d in descriptors if d.split(",")[1] != name]
        emit(f"missing {name}", others)
        for result in results:
            emit(f"{name} as {result}", others + [f"{labels[name]},{name},{result},ref"])

    label = labels["active_words"]
    others = [d for d in descriptors if d.split(",")[1] != "active_words"]
    emit("erased borrow", others + [f"{label},active_words,i64+bool,i64"])
    for symbol in ("active_or", "both_scaled", "product_bail", "active_words$own"):
        emit(f"pair alias {symbol}", others + [f"{label},{symbol},i64+bool,ref"])


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]))
    check_pairs(sys.argv[1], Path(sys.argv[2]))
