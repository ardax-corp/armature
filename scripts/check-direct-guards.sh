#!/usr/bin/env bash
# Arithmetic helper guards must release a live row before reporting failure.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-guards.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/direct_guards.coil -o "$work/input.ccoil"
roots=guard_add,guard_sub,guard_div,guard_rem,guard_left,guard_right,guard_mul
hooks=(--typed --array-len test_length --array-borrow test_borrow --retain-return test_retain
       --array-read test_read --share-row test_share --release test_release)
arches=(x86_64)
if [[ ${1:-} == --cross ]]; then arches+=(aarch64 riscv64 riscv64+v); fi
for arch in "${arches[@]}"; do
    for mode in plain optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize --debug-lines --unwind-tables); fi
        "$host" "$work/input.ccoil" "$roots" "$arch" report "${hooks[@]}" "${flags[@]}" >"$work/check.o"
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/check" tests/direct_guards.c tests/write_report.S "$work/check.o"
        python3 -B - "${arch%+v}" "$work/check" <<'PYTHON'
import resource
import signal
import struct
import subprocess
import sys

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
arch, binary = sys.argv[1:]
run = [binary] if arch == "x86_64" else ["qemu-" + arch, binary]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
# The arithmetic helpers fail at MIR v2, before testing row length.
# False positives would hide a distinct bounds error in the caller at v8.
for cases, reason in [("abcdefghi", 1), ("jk", 2), ("lmno", 4), ("pqrstuv", 5)]:
    expected = (1234568, 5, 8) if reason == 5 else (123458, reason, 2)
    for case in cases:
        for copy in "01":
            result = subprocess.run([*run, case + copy], capture_output=True, timeout=15)
            assert result.returncode == -trap, (arch, case, result)
            assert result.stdout == struct.pack("<qqq", *expected), (arch, case, expected, result)
PYTHON
    done
    echo "$arch direct live arithmetic guard checks passed"
done
