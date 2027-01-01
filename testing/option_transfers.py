"""Check both words of an imported option before a builder or comparison uses them."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def mutate(path, old, new):
    data = path.read_bytes()
    assert data.count(old) == 1, (path, old)
    path.write_bytes(data.replace(old, new))


def check(emitter, archive, work):
    selector = "target/archive-build/debug/armature-select"
    mixed = ("--mixed-pairs", "private_")

    def select(root, provider):
        proof = work / f"{root}-provider.cnmir"
        caller = work / f"{root}.cnmir"
        names, descriptor = subprocess.check_output([
            selector, "--option-bodies", proof, archive, "--closure", root, caller,
            f"option:@{provider}",
        ], text=True).splitlines()
        assert descriptor.split(",")[1:3] == [provider, "i64+i64"], descriptor
        assert provider not in names.split(","), names

        def emit(case, *flags, valid=False, binding="--import-option", bodies=True):
            args = [emitter, "x86_64", names, caller, "--coil-unwind", "panic",
                    "--defer", "queue_cleanup", binding, descriptor, *flags]
            if bodies:
                args.extend(["--option-bodies", proof])
            run = subprocess.run(args, capture_output=True)
            if valid:
                assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (root, case, run.stderr)
            else:
                assert run.returncode > 0 and not run.stdout, (root, case, run.stderr)

        return names, proof, emit

    # A caller cannot recover the private ownership mask from the public
    # pair ABI, even if its own forwarding functions have private entries.
    names, _, emit = select("gather_mixed", "mixed_choice")
    assert names == "gather_mixed,forward_mixed", names
    emit("mixed producer")
    emit("mixed producer with local mask", *mixed)

    # A zero tag is safe to release on its own. It cannot certify a raw
    # payload that could alias a live handle. Isolate that difference by
    # checking the same provider with and without a consuming builder.
    some = struct.pack("<BQI", 0, 1, 4)
    absent = struct.pack("<BQI", 0, 0, 4)
    _, proof, emit = select("forward_positive", "positive_value")
    mutate(proof, some, absent)
    emit("tag only", valid=True)
    names, proof, emit = select("collect_options", "positive_value")
    assert names == "collect_options,forward_positive", names
    emit("raw through forwarder", valid=True)
    emit("missing proof", bodies=False)
    emit("signature alone", binding="--import-borrowed", bodies=False)
    mutate(proof, some, absent)
    emit("raw payload under zero tag")
    emit("unknown transfer with local mask", *mixed)

    # The producer's signature and tag literal stay unchanged when an
    # untrusted load enters only one incoming arm of the computed payload.
    _, proof, emit = select("collect_adjusted", "adjusted")
    emit("computed payload", valid=True)
    mutate(proof, struct.pack("<BQI", 0, 4294967295, 7), struct.pack("<B3I", 11, 7, 0, 0))
    emit("unproven computed payload")

    for root in ("select_choices", "matches_choice"):
        _, proof, emit = select(root, "choice")
        emit("retained pair", valid=True)
        emit("signature alone", binding="--import-borrowed", bodies=False)
        read = struct.pack("<B5I3Q", 45, 2, 3, 0, 0, 1, 0, 0, 0)
        keeps = struct.pack("<BIIBBIIB", 52, 4, 2, 0, 52, 5, 3, 0)
        mutate(proof, struct.pack("<I", 3) + read + keeps, struct.pack("<I", 1) + read)
        emit("missing retains")


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "lanes.ccoil", Path(tmp))
