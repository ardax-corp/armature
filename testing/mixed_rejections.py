"""A mixed option call needs a checked body and a private mask entry on both sides."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def check(emitter, archive, work):
    selector = "target/archive-build/debug/armature-select"
    provider = work / "mixed.cnmir"
    caller = work / "caller.cnmir"
    names, descriptor = subprocess.check_output([
        selector, "--option-bodies", provider, archive, "--closure",
        "gather_mixed,matches_mixed", caller, "option:@mixed_choice",
    ], text=True).splitlines()
    assert names == "gather_mixed,matches_mixed,forward_mixed", names
    label, signature = descriptor.split(",", 1)
    assert signature == "mixed_choice,i64+i64,ref,i64", descriptor

    def emit(case, group, *flags, valid=False, prefix="private_", panic="panic", queue="queue_cleanup"):
        args = [emitter, "x86_64", *group, "--coil-unwind", panic]
        if queue:
            args.extend(["--defer", queue])
        if prefix:
            args.extend(["--mixed-pairs", prefix])
        run = subprocess.run([*args, *flags], capture_output=True)
        if valid:
            assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (case, run.stderr)
        else:
            assert run.returncode > 0 and not run.stdout, (case, run.stderr)

    definition = ("mixed_choice", provider)
    consumer = (names, caller)
    export = ("--export-mixed", "mixed_choice")
    binding = ("--import-mixed", descriptor)
    proof = ("--option-bodies", provider)
    for group, flags in ((definition, export), (consumer, (*binding, *proof))):
        emit("original", group, *flags, valid=True)
        emit("no prefix", group, *flags, prefix=None)
        emit("no cleanup", group, *flags, queue=None)
        emit("panic hook aliases implementation", group, *flags, panic="private_mixed_choice")
        emit("cleanup hook aliases implementation", group, *flags, queue="private_mixed_choice")

    emit("unknown export", definition, "--export-mixed", "missing")
    emit("duplicate export", definition, *export, *export)
    emit("duplicate import", consumer, *binding, *binding, *proof)
    emit("both option and mixed", consumer, *binding, "--import-option", descriptor, *proof)
    emit("no proof", consumer, *binding)
    emit("wrong proof", consumer, *binding, "--option-bodies", caller)
    emit("public pair ABI", consumer, "--import-option", descriptor, *proof)
    emit("wrong label", consumer, "--import-mixed", f"{int(label) + 1},{signature}", *proof)
    emit("erased borrow", consumer, "--import-mixed", descriptor.replace(",ref,", ",i64,"), *proof)

    # A standalone forwarder has no checked consumer to use the mask.
    forward = work / "forward.cnmir"
    result = subprocess.check_output([
        selector, archive, "--select", "forward_mixed", forward,
    ], text=True)
    assert result.strip() == "forward_mixed", result
    emit("unused private entry", ("forward_mixed", forward), *binding, *proof)

    # Replace Some(x) with Some(1). The provider still has exactly the same
    # name, signature, tag and retained read. It now needs no ownership mask.
    data = provider.read_bytes()
    raw = struct.pack("<BBIBII", 2, 1, 1, 1, 9, 0)
    assert data.count(raw) == 1
    uniform = work / "uniform.cnmir"
    uniform.write_bytes(data.replace(raw, struct.pack("<BBIBII", 2, 1, 9, 1, 9, 0)))
    emit("ordinary retained pair", consumer, "--import-option", descriptor,
         "--option-bodies", uniform, valid=True)
    emit("uniform export", ("mixed_choice", uniform), *export)
    emit("uniform import", consumer, *binding, "--option-bodies", uniform)


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "lanes.ccoil", Path(tmp))
