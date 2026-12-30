"""Check static extern binding against a real format-35 call and damaged variants."""
from pathlib import Path
import struct
import subprocess
import sys

work = Path(sys.argv[1])
driver = Path("target/archive-build/debug/armature-select")
section = subprocess.check_output([driver, work / "externs.ccoil", "weight"])
path = work / "externs.cnmir"
args = ["target/armature-emit", "x86_64", "weight", path,
        "--extern", "labs", "my_labs", "i64,i64",
        "--extern", "fabs", "my_fabs", "f64,f64", "--optimize"]


def emit(data):
    path.write_bytes(data)
    return subprocess.run(args, capture_output=True)


result = emit(section)
assert result.returncode == 0, result.stderr
assert b"my_labs\0" in result.stdout and b"my_fabs\0" in result.stdout

# ExternCall, destination, length-prefixed name, arity, tag, result,
# variadic marker, layouts, operand count, then three handles and x.
name = section.index(b"labs")
assert section[name - 9] == 51
assert struct.unpack_from("<IIIBII", section, name + 4) == (1, 0, 0, 0, 0, 4)
handles = name + 25
clear = handles + 16
assert section[clear] == 0 and section[clear + 13] == 34 and section[clear + 26] == 53
for offset, replacement in [
    (name + 16, 1),                 # variadic marker
    (handles, section[handles + 4]),  # substitute the function ID for the library
    (handles + 12, section[handles]),  # leak the library handle as an int
    (clear + 1, 1),                 # clear to a nonzero value
    (clear + 18, 99),               # overwrite a different root
    (clear + 31, section[handles + 4]),  # release a different handle
    (clear + 35, 1),                # conditional release
]:
    bad = bytearray(section)
    assert bad[offset] != replacement
    bad[offset] = replacement
    rejected = emit(bad)
    assert rejected.returncode and not rejected.stdout and b"Err(" in rejected.stderr, (
        offset, rejected.stderr
    )
print("Scalar extern remapping and handle validation passed")
