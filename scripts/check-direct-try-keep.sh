#!/usr/bin/env bash
# Failed compaction leaves the retained input with the caller until cleanup.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-try-keep.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/text_rows.coil
"${COIL:-coil}" compile --root "$stdlib" --fold-calls off --auto-par off "$src" -o "$work/input.ccoil"
roots=write_text
hooks=(--typed --array-len test_length --release test_release --array-replace test_replace --retain-return test_retain --try-keep-text try_keep)
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        opts=("$roots" "$arch" report "${hooks[@]}")
        if [[ $flags == 3 ]]; then opts+=(--optimize --debug-lines --unwind-tables); fi
        "$host" "$work/input.ccoil" "${opts[@]}" >"$work/check.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/check.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_try_keep-$flags.o"
            fi
            continue
        fi
        if [[ $arch == x86_64 ]]; then
            "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
            cmp "$work/check.o" "$work/source.o"
            if [[ $flags == 3 ]]; then
                scripts/run-linux-fixture.sh x86_64 "$work/walk" tests/direct_try_keep.c "$work/check.o" -DWALK_OWNER
            fi
        elif [[ ${1:-} != --cross ]]; then
            continue
        fi
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/check" tests/direct_try_keep.c \
            tests/write_report.S "$work/check.o" -DCHECK_FAILURES
        LC_ALL=C python3 -B - "${arch%+v}" "$work/check" "$flags" <<'PYTHON'
from collections import Counter
from itertools import product
import resource
import signal
import struct
import subprocess
import sys

arch, binary, flags = sys.argv[1:]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
run = [binary] if arch == "x86_64" else ["qemu-" + arch, binary]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
# Retain (2), compact (3), length (4), release (6). A failed keep must
# release the retained input even when an invalid index would also fail.
for copy, alias, kind in product("01", "01", "kxb"):
    case = copy + alias + kind
    result = subprocess.run([*run, case], capture_output=True, timeout=15)
    expected = (2346, 5, 3) if kind == "b" else (236, 0, 5)
    assert result.returncode == -trap, (arch, case, result)
    assert result.stdout == struct.pack("<qqq", *expected), (arch, case, expected, result)

if flags == "3":
    def rows(option):
        return map(str.split, subprocess.check_output(["readelf", option, binary + ".o"], text=True).splitlines())

    lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
             if len(r) >= 3 and r[0].endswith("text_rows.coil") and r[1].isdigit()}
    calls = Counter((r[4], lines[int(r[0], 16) - (arch == "x86_64")]) for r in rows("-Wr")
                    if len(r) >= 5 and r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"})
    assert calls == Counter({("test_retain", 5): 1, ("try_keep", 5): 1, ("test_length", 5): 1,
                             ("test_replace", 5): 1, ("test_release", 5): 2, ("report", 5): 2}), (arch, calls)
PYTHON
    done
    echo "$arch fallible text replacement checks passed"
done
