#!/usr/bin/env bash
# Throw through ELF landing pads. --cross adds statically linked guests under QEMU.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
export LC_ALL=C
mkdir -p target
work=$(mktemp -d target/cleanup-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
obj="$work/cleanup.o"
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/cleanup_unwind.coil -o "$work/emit"

check_object() {
    python3 - "$1" "$2" <<'PYTHON'
from collections import Counter
import subprocess
import sys

obj, arch = sys.argv[1:]
relative, absolute, call = {
    "x86_64": ("R_X86_64_PC32", None, "R_X86_64_PLT32"),
    "aarch64": ("R_AARCH64_PREL32", "R_AARCH64_ABS64", "R_AARCH64_CALL26"),
    "riscv64": ("R_RISCV_32_PCREL", "R_RISCV_64", "R_RISCV_CALL_PLT"),
}[arch]

def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

# Both unwind sections must be mapped read-only, including in PIEs.
sections = {}
for line in readelf("-WS").splitlines():
    if "]" in line:
        fields = line.split("]", 1)[1].split()
        if fields and fields[0] in {".eh_frame", ".gcc_except_table"}:
            assert fields[1] == "PROGBITS" and fields[6] == "A", fields
            sections[fields[0]] = int(fields[4], 16)
        elif fields and fields[0] == ".data.rel.ro":
            assert fields[1] == "PROGBITS" and fields[6] == "WA", fields
            assert int(fields[4], 16) == 8 and int(fields[-1]) >= 8, fields
            sections[fields[0]] = int(fields[4], 16)
assert sections[".eh_frame"] and sections[".gcc_except_table"], sections

# The CIE reaches the personality through a GOT slot on x86-64 and a
# local pointer in .data.rel.ro on AArch64 and RV64.
relocs = {}
for section in readelf("-Wr").split("Relocation section '")[1:]:
    name = section.split("'", 1)[0]
    relocs[name] = [r for r in map(str.split, section.splitlines()) if len(r) == 7 and r[2].startswith("R_")]
eh = relocs[".rela.eh_frame"]
if arch == "x86_64":
    pointer = "R_X86_64_GOTPCREL", "__gcc_personality_v0"
else:
    assert ".data.rel.ro" in sections
    [slot] = relocs[".rela.data.rel.ro"]
    assert int(slot[0], 16) == 0 and slot[2] == absolute, slot
    assert slot[4:] == ["__gcc_personality_v0", "+", "0"], slot
    pointer = relative, ".data.rel.ro"
[personality] = [r for r in eh if (r[2], r[4]) == pointer]
assert personality[5:] == ["+", "0"], personality
assert len(eh) == 6 and sum(r[2] == relative and r[4] == ".text" for r in eh) == 3, eh
tables = [r for r in eh if r[4] == ".gcc_except_table"]
assert len(tables) == 2 and all(r[2] == relative and r[5] == "+" for r in tables), eh
offsets = sorted(int(r[6], 16) for r in tables)
assert offsets[0] == 0 < offsets[1] < sections[".gcc_except_table"], offsets
addend = ["-", "4"] if arch == "x86_64" else ["+", "0"]
calls = Counter(r[4] for r in relocs[".rela.text"] if r[2] == call and r[5:] == addend)
assert calls == Counter(read_row=1, guarded_read=1, release_row=1, release_outer=1, _Unwind_Resume=2), calls
PYTHON
}

check_frames() {
    # Decode the frames after linking. readelf cannot resolve an indirect
    # GOTPCREL personality pointer in a relocatable object.
    python3 - "$1" <<'PYTHON'
import re
import subprocess
import sys

def readelf(option):
    return subprocess.check_output(["readelf", option, sys.argv[1]], text=True)

frames = readelf("-wf")
cie = dict(re.findall(r'^([0-9a-f]+) .* CIE\n.*\n\s*Augmentation:\s+"([^"]+)"', frames, re.M))
ranges = {(int(a, 16), int(b, 16)): cie[c] for c, a, b in
          re.findall(r" FDE cie=([0-9a-f]+) pc=([0-9a-f]+)\.\.([0-9a-f]+)", frames)}
symbols = {r[7]: (int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"}
for name in ("guarded_read", "guarded_next", "plain_next"):
    pc, size = symbols[name]
    expected = "zR" if name == "plain_next" else "zPLR"
    assert ranges[pc, pc + size] == expected, (name, ranges)
PYTHON
}

"$work/emit" >"$obj"
check_object "$obj" x86_64
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer -Wl,-z,text)
for mode in pie nonpie; do
    if [[ $mode == pie ]]; then link=(-fPIE -pie); else link=(-fno-pie -no-pie); fi
    c++ "${flags[@]}" "${link[@]}" tests/cleanup_unwind.cpp "$obj" -o "$work/$mode"
    check_frames "$work/$mode"
    "$work/$mode"
    echo "x86_64 ELF cleanup and C++ resume passed ($mode)"
done

# The executable supplies the imported read and release functions. No
# dynamic loader writes to read-only code or exception tables are needed.
c++ -shared -Wl,-z,text "$obj" -o "$work/libcleanup.so"
c++ "${flags[@]}" tests/cleanup_unwind.cpp -L"$work" -lcleanup -o "$work/shared"
LD_LIBRARY_PATH="$work${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$work/shared"
echo "x86_64 ELF cleanup and C++ resume passed (shared library)"

if [[ ${1:-} == --cross ]]; then
    for arch in aarch64 riscv64; do
        "$work/emit" "$arch" >"$work/$arch.o"
        check_object "$work/$arch.o" "$arch"
        "$arch-linux-gnu-g++" "${flags[@]}" -static tests/cleanup_unwind.cpp "$work/$arch.o" -o "$work/$arch"
        check_frames "$work/$arch"
        "qemu-$arch" "$work/$arch"
        echo "$arch ELF cleanup and C++ resume passed (static)"
    done
fi
