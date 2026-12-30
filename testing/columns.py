"""Both loop owners must follow the correct incoming edge and final transfer."""
from pathlib import Path
import struct
import subprocess
import sys

section = Path(sys.argv[1])
data = section.read_bytes()
names = ("fill_buffers,pack_buffers,encode_words,index_buffers,alternate,repeat_buffer,"
         "Vec::with_capacity$scalar,Vec::with_capacity$bytes,Vec::with_capacity$ptr")
command = ["target/armature-emit", "x86_64", names,
           section, "--coil-unwind", "panic", "--defer", "queue_cleanup"]
valid = subprocess.run(command, capture_output=True, check=True)
assert valid.stdout.startswith(b"\x7fELF")


def reject(fmt, before, after, message):
    old = struct.pack("<" + fmt, *before)
    assert data.count(old) == 1
    section.write_bytes(data.replace(old, struct.pack("<" + fmt, *after)))
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


phi = (7, 3, 29, 2, 0, 2, 2, 13)
for wrong in (9, 29):
    reject("BBIIIIII", phi, (*phi[:-1], wrong), "wrong MIR lane builder phi input")
reject("BBIIIIII", phi, (*phi[:5], 1, 2, 13), "wrong MIR lane builder phi input")
for stale in (2, 27):
    reject("BIII", (17, 13, 29, 12), (17, 13, stale, 12), "inactive MIR lane builder")
reject("BIIII", (62, 24, 20, 29, 2), (62, 24, 20, 27, 2), "inactive MIR builder field transfer")
reject("BIIII", (13, 23, 20, 27, 1), (62, 23, 20, 27, 1), "expected owned MIR builder field transfer")
reject("BIIB", (53, 36, 27, 0), (53, 36, 29, 0), "unexpected MIR cleanup word")

# Each handle is valid on its own. Swapping both on the back edge would
# silently reverse which owner is queued in each slot after one iteration.
first = (7, 3, 27, 2, 0, 1, 2, 9)
reject("BBIIIIIIBBIIIIII", first + phi, (*first[:-1], 13, *phi[:-1], 9),
       "inconsistent MIR element ownership at join")
reject("BIII", (34, 34, 0, 33), (34, 34, 1, 33), "wrong MIR builder home clear")
reject("IIIBIIB", (3, 0, 41, 52, 35, 20, 0), (3, 0, 37, 52, 35, 20, 0),
       "expected scalar and two MIR builder fields")

# The packed constructor permits only byte-sized appends. Neither an
# arbitrary integer nor a mask that preserves a ninth bit is sufficient.
error = "incompatible MIR vector storage or constructor"
# A valid append cannot hide an unmasked value at the other push site.
reject("BIII", (17, 12, 23, 11), (17, 12, 23, 8), error)
reject("BIII", (17, 18, 12, 17), (17, 18, 12, 15), error)
reject("BIII", (17, 16, 32, 15), (17, 16, 32, 13), error)
for bad in (256, 511, (1 << 64) - 1):
    reject("BQI", (0, 255, 14), (0, bad, 14), error)
reject("BBBIII", (3, 5, 0, 15, 13, 14), (3, 6, 0, 15, 13, 14), error)
reject("BIBII", (16, 1, 0, 0, 3), (16, 1, 0, 0, 2), error)
reject("BIBII", (16, 1, 0, 0, 1), (16, 1, 0, 0, 3), error)

# Only borrowed argument handles may reach pointer storage. Reject
# self-insertion, sibling owners, owned moves and scalar/reference swaps.
borrow = "expected borrowed MIR builder reference"
for bad in (2, 3, 10, 28, 30):
    reject("BIII", (17, 14, 30, 1), (17, 14, 30, bad), borrow)
reject("BIII", (17, 13, 10, 2), (60, 13, 10, 2), borrow)
reject("BIII", (17, 14, 30, 1), (17, 14, 30, 5), error)
reject("BIII", (17, 10, 28, 5), (17, 10, 28, 1), error)
reject("BIII", (17, 13, 10, 2), (17, 13, 21, 2), "inactive MIR lane builder")
for storage in (1, 3):
    reject("BIBII", (16, 1, 0, 0, 2), (16, 1, 0, 0, storage), error)

# A bulk fill has an in-place destination, borrowed element and I64 count.
fill = (28, 26, 0, 175, 0, 3, 2, 1, 0)
for i, bad, reason in ((3, 113, "unexpected MIR cleanup word"),
                       (5, 2, "unexpected MIR cleanup word"),
                       (6, 1, "inactive MIR vector fill"),
                       (7, 2, "expected borrowed MIR reference argument"),
                       (8, 1, "unsupported MIR type 3")):
    reject("BIBIBIIII", fill, (*fill[:i], bad, *fill[i+1:]), reason)

# Operand order does not matter. A smaller mask and a literal fit too.
masked = struct.pack("<BBBIII", 3, 5, 0, 15, 13, 14)
reverse = struct.pack("<BBBIII", 3, 5, 0, 15, 14, 13)
for candidate in (data.replace(masked, reverse),
                  data.replace(struct.pack("<BIII", 17, 16, 32, 15), struct.pack("<BIII", 17, 16, 32, 12)),
                  data.replace(struct.pack("<BQI", 0, 255, 14), struct.pack("<BQI", 0, 127, 14))):
    section.write_bytes(candidate)
    assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")

# Each consuming input must have a distinct initial home, a matching
# clear/release and a separate slot even when the caller passes aliases.
section = Path(sys.argv[2])
data = section.read_bytes()
command[2] = ("index_buffers$own,alternate$own,repeat_buffer$own,"
              "Vec::with_capacity$scalar,Vec::with_capacity$ptr")
command[3] = section
assert subprocess.run(command, capture_output=True, check=True).stdout.startswith(b"\x7fELF")
missing = subprocess.run(command[:-2], capture_output=True)
assert missing.returncode and not missing.stdout
reject("BIII", (34, 32, 1, 31), (34, 32, 0, 31), "unexpected MIR cleanup word")
reject("BIII", (34, 36, 1, 35), (34, 36, 0, 35), "wrong MIR builder input clear")
reject("BIIB", (53, 28, 2, 0), (53, 28, 1, 0), "unexpected MIR cleanup word")
reject("BIIB", (53, 38, 1, 0), (53, 38, 30, 0), "unexpected MIR cleanup word")
reject("BIIB", (53, 28, 1, 0), (53, 28, 2, 0), "unexpected MIR cleanup word")
reject("BIIBBBII", (53, 28, 2, 0, 2, 1, 21, 0), (53, 28, 2, 0, 2, 1, 1, 0), "wrong MIR lane builder return")

# Move the complete, internally balanced release sequence from the exit
# to the back edge. All counts and SSA IDs remain valid, but the next
# iteration would use both inputs after their owners had been released.
loop = struct.pack("<IIBIII", 2, 3, 17, 10, 21, 1)
edge = struct.pack("<BIII", 0, 1, 3, 6)
assert data.count(loop) == 1
body = data.index(loop) + 8
jump = body + 2 * struct.calcsize("<BIII") + struct.calcsize("<BBBIII")
assert data[jump:jump + len(edge)] == edge
start = jump + len(edge)
end = start + 2 * struct.calcsize("<BQIBIIIBIIB")
assert data[end:end + 6] == struct.pack("<BBI", 2, 1, 21)
for move in (False, True):
    drops = data[start:end] if move else b""
    section.write_bytes(data[:body-4] + struct.pack("<I", 9 if move else 3)
                        + data[body:jump] + drops + edge[:-4] + bytes(4) + data[end:])
    run = subprocess.run(command, capture_output=True)
    assert run.returncode and not run.stdout and b"incomplete MIR builder input release" in run.stderr, run
