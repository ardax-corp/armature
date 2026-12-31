#!/usr/bin/env bash
# The host throws directly from a fallible text preparation or length hook.
set -euo pipefail
cd "$(dirname "$0")/.."
export LC_ALL=C
mkdir -p target
work=$(mktemp -d target/direct-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/text_rows.coil -o "$work/input.ccoil"
hooks=(--typed --unwind-tables --cleanup-on-unwind --release test_release
       --array-len test_length --array-replace test_replace --retain-return test_retain --try-keep-text try_keep)
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer -Wl,-z,text)
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    for mode in plain optimized; do
        opts=("${hooks[@]}")
        if [[ $mode == optimized ]]; then opts+=(--optimize --debug-lines); fi
        "$host" "$work/input.ccoil" write_text "$arch" report "${opts[@]}" >"$work/cleanup.o"
        "${compiler[@]}" "${flags[@]}" tests/direct_cleanup.cpp "$work/cleanup.o" -o "$work/run"
        "${run[@]}" "$work/run"
    done

    # Pin source attribution for both throwing calls and both explicit failures.
    python3 - "$arch" "$work/cleanup.o" <<'PYTHON'
from collections import Counter
import subprocess
import sys

arch, obj = sys.argv[1:]
def rows(option):
    return [s.split() for s in subprocess.check_output(["readelf", option, obj], text=True).splitlines()]

lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
         if len(r) >= 3 and r[0].endswith("text_rows.coil") and r[1].isdigit()}
expected = Counter({("test_retain", 5): 1, ("try_keep", 5): 1, ("test_length", 5): 1,
                    ("test_replace", 5): 1, ("report", 5): 2})
names = {name for name, _ in expected}
calls = Counter((r[4], lines.get(int(r[0], 16) - (arch == "x86_64"))) for r in rows("-Wr")
                if len(r) >= 5 and r[4] in names and
                r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"})
assert calls == expected, (arch, calls)
PYTHON
    echo "$arch direct text cleanup passed (plain and optimized)"
done
