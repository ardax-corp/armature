"""Reject malformed wide lane reads before emitting any code."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def lane(destinations, array=0, index=1, shape=(0, 0, 0)):
    first, second, *more = destinations
    return struct.pack(f"<B3I{len(more)}I2I3Q", 45, first, second, len(more),
                       *more, array, index, *shape)


def mutation_fixture(emitter, archive, work, name, record, *flags):
    path = work / f"{name}.cnmir"
    result = subprocess.check_output(["target/archive-build/debug/armature-select",
                                      archive, "--select", name, path], text=True)
    assert result.strip() == name, result
    data = path.read_bytes()
    assert data.count(record) == 1, name
    before, after = data.split(record)

    def emit(case, replacement, valid=False, hook="panic", suffix=after):
        path.write_bytes(before + replacement + suffix)
        run = subprocess.run([emitter, "x86_64", name, path, "--coil-unwind", hook, *flags],
                             capture_output=True)
        if valid:
            assert not run.returncode and run.stdout.startswith(b"\x7fELF"), (case, run.stderr)
        else:
            assert run.returncode > 0 and not run.stdout, (case, run.stderr)

    emit(name, record, valid=True)
    return emit


def check(emitter, archive, work):
    # v0 is the borrowed array, v1 the index, and v2..4 the three
    # destinations (I64, Bool, F64). v5 is an unused heap reference.
    ids = (2, 3, 4)
    read = lane(ids)
    emit = mutation_fixture(emitter, archive, work, "weight3", read)
    emit("numeric array", lane(ids, array=1))
    emit("non-parameter array", lane(ids, array=5))
    emit("heap index", lane(ids, index=0))
    emit("out-of-range index ID", lane(ids, index=0xffffffff))
    emit("reserved hook", read, hook="coil_native_lane_index_wide")
    for field in range(3):
        for invalid in (5, 0xffffffff):
            changed = list(ids)
            changed[field] = invalid
            emit(f"invalid field {field} ID {invalid}", lane(changed))
        for bit in (1, 1 << 63):
            masks = [0, 0, 0]
            masks[field] = bit
            emit(f"shape mask {field} bit {bit}", lane(ids, shape=masks))

    # The count covers only destinations after the first two. Neither a
    # forged count nor a short record may consume bytes of the next field.
    for count in (0, 2, 15, 0xffffffff):
        emit(f"wrong extra count {count}", read[:9] + struct.pack("<I", count) + read[13:])
    for end in (12, 16, 24, 32, len(read) - 1):
        emit(f"truncated at {end}", read[:end], suffix=b"")

    # All four outputs have the same width, so type checks alone cannot
    # distinguish duplicates or redefinitions across successive reads.
    ids = (13, 14, 15, 16)
    emit = mutation_fixture(emitter, archive, work, "mix4", lane(ids, index=2))
    for pos in range(len(ids)):
        for duplicate in (*ids[:pos], 1, 3):
            changed = list(ids)
            changed[pos] = duplicate
            emit(f"alias field {pos} with v{duplicate}", lane(changed, index=2))

    # All but the last destination are dead in flag16. Duplicating one
    # or adding an unused seventeenth scalar must still fail validation.
    ids = tuple(range(2, 18))
    emit = mutation_fixture(emitter, archive, work, "flag16", lane(ids))
    emit("seventeenth field", lane((*ids, 20)))
    emit("duplicate dead field", lane((*ids[:-2], ids[0], ids[-1])))
    emit("heap reference in dead field", lane((*ids[:-2], 18, ids[-1])))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_lanes.ccoil", Path(tmp))
