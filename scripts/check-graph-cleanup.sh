#!/usr/bin/env bash
# Check independent call-site cleanups inside generated graph functions.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/graph-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/graph_cleanup.coil -o "$work/emit"

check_object() {
    python3 - "$1" "$2" <<'PYTHON'
from io import BytesIO
from pathlib import Path
import subprocess
import sys

obj, arch = sys.argv[1:]
def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

symbols = {r[7]: (int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"}
# Callee, total number of calls, and release order for each protected site.
ordered = [["drop_last", "drop_first", "drop_middle"]]
plans = {
    "process": ("step", 2, [["drop_first"], ["drop_second"]]),
    "choose": ("step", 2, [["drop_first"]]),
    "batch": ("batch_step", 1, ordered),
    "via_name": ("wide_step", 1, ordered),
    "via_pointer": (None, 0, ordered),
    "pressure": ("probe", 1, [["drop_value"] * 33]),
    "remapped": ("probe", 1, [["drop_remapped"]]),
}
assert set(symbols) == set(plans), symbols

elf = Path(obj).read_bytes()
sections = readelf("-WS").splitlines()
def contents(name, flags):
    [section] = [s.split("]", 1)[1].split() for s in sections if f"] {name} " in s]
    offset, size = int(section[3], 16), int(section[4], 16)
    data = elf[offset:offset + size]
    assert section[6] == flags and len(data) == size, section
    return data

text = contents(".text", "AX")
data = contents(".gcc_except_table", "A")
size = len(data)

def check_indirect(code):
    # A register call has no relocation. Decode the LSDA interval itself.
    insn = int.from_bytes(code, "little")
    if arch == "x86_64":
        assert len(code) == 3 and code[0] in (0x40, 0x41) and code[1] == 0xff and code[2] & 0xf8 == 0xd0, code
    elif arch == "aarch64":
        assert len(code) == 4 and insn & ~0x3e0 == 0xd63f0000, code  # BLR Xn
    else:
        assert len(code) == 4 and insn & ~0xf8000 == 0xe7, code  # JALR ra, rs1, 0

# Each FDE points first to its function and then to its LSDA.
tables = {}
calls = []
kind, width = {"x86_64": ("R_X86_64_PLT32", 4), "aarch64": ("R_AARCH64_CALL26", 4),
               "riscv64": ("R_RISCV_CALL_PLT", 8)}[arch]
for r in map(str.split, readelf("-Wr").splitlines()):
    if len(r) != 7 or not r[2].startswith("R_"):
        continue
    if r[4] == ".text":
        pc = int(r[6], 16)
    elif r[4] == ".gcc_except_table":
        tables[pc] = int(r[6], 16)
    elif r[2] == kind:
        # The unwinder looks up the byte immediately before the return PC.
        calls.append((int(r[0], 16) + width - 1, r[4]))
assert len(tables) == len(set(tables.values())) == len(plans), tables

def uleb(stream):
    value = 0
    for shift in range(0, 64, 7):
        b = stream.read(1)[0]
        value |= (b & 127) << shift
        if b < 128:
            return value
    raise AssertionError("oversized ULEB128")

stream = BytesIO(data)
for name, (base, length) in symbols.items():
    callee, total, releases = plans[name]
    count = len(releases)
    site = tables[base]
    stream.seek(site)
    assert stream.read(3) == bytes([255, 255, 1]), (name, data)
    payload = uleb(stream)
    end = stream.tell() + payload
    assert end <= min((x for x in tables.values() if x > site), default=size)
    local = [(pc - base, target) for pc, target in calls if base <= pc < base + length]
    assert sum(target == callee for _, target in local) == total, local
    last = 0
    pads = []
    for _ in range(count):
        start, span, landing, action = (uleb(stream) for _ in range(4))
        assert last <= start < start + span <= length and action == 0, name
        last = start + span
        assert 0 < landing < length, (name, landing)
        pads.append(landing)
        if callee is None:
            check_indirect(text[base + start:base + last])
        else:
            assert span == width + (arch == "x86_64") and (last - 1, callee) in local, local
    assert stream.tell() == end and len(set(pads)) == count, name
    # Each landing pad releases its owners in order, then resumes unwinding.
    for landing, release in zip(pads, releases):
        limit = min((p for p in pads if p > landing), default=length)
        assert [target for pc, target in local if landing <= pc < limit] == release + ["_Unwind_Resume"], local
PYTHON
}

flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer -Wl,-z,text)
"$work/emit" >"$work/host.o"
check_object "$work/host.o" x86_64
for mode in pie nonpie; do
    if [[ $mode == pie ]]; then link=(-fPIE -pie); else link=(-fno-pie -no-pie); fi
    c++ "${flags[@]}" "${link[@]}" tests/graph_cleanup.cpp "$work/host.o" -o "$work/$mode"
    "$work/$mode"
    echo "x86_64 graph cleanup passed ($mode)"
done
c++ -shared -Wl,-z,text "$work/host.o" -o "$work/libgraph.so"
c++ "${flags[@]}" tests/graph_cleanup.cpp -L"$work" -lgraph -o "$work/shared"
LD_LIBRARY_PATH="$work${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$work/shared"
echo "x86_64 graph cleanup passed (shared library)"

if [[ ${1:-} == --cross ]]; then
    for arch in aarch64 riscv64; do
        "$work/emit" "$arch" >"$work/$arch.o"
        check_object "$work/$arch.o" "$arch"
        "$arch-linux-gnu-g++" "${flags[@]}" -static tests/graph_cleanup.cpp "$work/$arch.o" -o "$work/$arch"
        "qemu-$arch" "$work/$arch"
        echo "$arch graph cleanup passed (static)"
    done
fi
