#!/usr/bin/env bash
# Run after build-library.sh. The C producer uses only the public shared-library API.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/guard-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$lib" -Iinterface tests/typed_guard_cleanup.c \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/host"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    for flags in 2 3; do
        "$work/host" "$arch" "$flags" >"$work/plain.o"
        "$work/host" "$arch" "$flags" debug >"$work/debug.o"
        # Each reporter relocation must land on a distinct original guard
        # source row, even when a trap and several drops share its block.
        python3 - "$arch" "$work/debug.o" <<'PYTHON'
import re
import subprocess
import sys

arch, obj = sys.argv[1:]
relocs = subprocess.check_output(["readelf", "-Wr", obj], text=True)
lines = subprocess.check_output(["readelf", "-wL", obj], text=True)
pcs = [int(f[0], 16) - (arch == "x86_64") for f in map(str.split, relocs.splitlines())
       if len(f) >= 5 and f[4] == "report_guard"]
rows = {int(pc, 0): int(line) for line, pc in re.findall(r"guards[.]coil\s+(\d+)\s+(\S+)", lines)}
assert sorted(rows[pc] for pc in pcs) == [110, 120, 130, 140, 141, 142], (pcs, rows)
PYTHON
        for object in plain debug; do
            "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
                -fomit-frame-pointer -Wl,-z,text tests/guard_cleanup.cpp "$work/$object.o" -o "$work/run"
            "${run[@]}" "$work/run"
        done
    done
    echo "$arch checked guards with live owners passed (plain and optimized, with and without debug rows)"
done
