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
roots+=,guard_sum_mul,guard_div_rem,guard_rem_add,guard_shifts,guard_early,guard_nested
roots+=,guard_pipeline,guard_route,guard_predicate,guard_pow,guard_pow_add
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
# Straight-line helpers start at v2. Dependent operations follow at
# v3 or v5 depending on the helper's intervening constants and bitwise
# instructions. A valid but out-of-range result reaches the caller at v8.
failures = [
    ("abcdefghiAE", 1, 2), ("jkDH", 2, 2), ("lmnoKM", 4, 2),
    ("B", 1, 3), ("F", 2, 5), ("I", 1, 5), ("L", 4, 3),
    # Early returns and nested branches. The final v19 addition takes
    # the phi result from the selected arm, including the nested join.
    ("N", 1, 6), ("OR", 1, 9), ("Q", 2, 9), ("S", 1, 12), ("T", 1, 16),
    ("UVW", 1, 19), ("pqrstuvCGJPXY8", 5, 8),
    # The failing site's ID belongs to the innermost executed operation,
    # not the caller's v6 or v9 direct call instruction.
    ("0", 2, 2), ("1259", 1, 2), ("36", 1, 3), ("47", 1, 4),
    # Bool predicate overflow, both branch arms and the caller's bounds check.
    ("w", 1, 3), ("x", 2, 5), ("y", 1, 5), ("z", 1, 8), ("Z", 5, 8),
    # checked_pow v2, checked_pow_add v7 then v9. Only a successful
    # helper reaches the row length hook and the caller's v8 bounds test.
    ("-_", 3, 2), ("^*/=", 1, 2), ("<>%:", 5, 8),
    ("!", 3, 7), ("?", 1, 7), ("+", 1, 9),
]
for cases, reason, site in failures:
    expected = (1234568 if reason == 5 else 123458, reason, site)
    for case in cases:
        for copy in "01":
            result = subprocess.run([*run, case + copy], capture_output=True, timeout=15)
            assert result.returncode == -trap, (arch, case, result)
            assert result.stdout == struct.pack("<qqq", *expected), (arch, case, expected, result)
PYTHON
    done
    echo "$arch direct live arithmetic guard checks passed"
done
