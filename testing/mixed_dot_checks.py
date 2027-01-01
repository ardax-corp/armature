"""Guard the two independently typed loads in format 35 reductions."""

import struct


def mixed_dot_checks(fixture_bodies, reject):
    header, bodies = fixture_bodies("rounded")
    body = bodies["singles_dot"]

    # Each operand of this product is ROUND32(Load). Convert an integer
    # load to F64 on one side to exercise a mixed expression.
    def load(op, handle, lane, offset=29):
        return struct.pack("<BBBIIB", 4, op, 2, handle, offset, lane)

    pair = load(81, 0, 3) + load(81, 1, 3)
    assert body.count(pair) == 1

    def bad(left, right, error):
        data = header + struct.pack("<I", 1) + body.replace(pair, left + right)
        reject(data, error, "singles_dot", "--coil-unwind", "report_panic")

    # One handle cannot be both integer and float. A distinct offset
    # (v2 is the starting index) must not bypass the check.
    for offset in (29, 2):
        bad(load(81, 0, 3), load(38, 0, 1, offset), "conflicting MIR reduction element types")
        bad(load(38, 1, 1), load(81, 1, 3, offset), "conflicting MIR reduction element types")

    # The lane tag must match the enclosing operation on either input.
    bad(load(38, 0, 3), load(81, 1, 3), "unexpected MIR tag")
    bad(load(38, 0, 1), load(81, 1, 1), "unexpected MIR tag")
    # A valid conversion cannot turn a scalar argument into a borrowed vector.
    bad(load(38, 2, 1), load(81, 1, 3), "expected borrowed MIR reduction input")
    bad(load(81, 0, 3), load(38, 2, 1), "expected borrowed MIR reduction input")
