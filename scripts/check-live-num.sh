#!/usr/bin/env bash
# Check shared-row lifetime across integer and floating-point helpers.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/live-num.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/live_num.coil
"${COIL:-coil}" compile --root "$stdlib" --fold-calls off --auto-par off "$src" -o "$work/input.ccoil"
hooks=(--typed --array-len test_length --array-borrow test_borrow --retain-return test_retain
       --array-read test_read --share-row test_share --release test_release)
# A converted float can determine a read index, but cannot be replayed to
# predict an integer overflow while the row is held.
if "$host" "$work/input.ccoil" guard_dependent x86_64 report "${hooks[@]}" --optimize \
    >"$work/rejected.o" 2>"$work/rejected.err"; then
    echo "unexpected acceptance of a float-dependent overflow guard" >&2
    exit 1
fi
test ! -s "$work/rejected.o"
grep -q 'dependent_index.*Checked operands' "$work/rejected.err"

arches=(x86_64)
if [[ ${1:-} == --cross ]]; then arches+=(aarch64 riscv64 riscv64+v); fi
for arch in "${arches[@]}"; do
    for mode in plain optimized; do
        options=(guard_numeric,guard_floating,guard_mixed,guard_joined "$arch" report "${hooks[@]}")
        if [[ $mode == optimized ]]; then options+=(--optimize --debug-lines --unwind-tables); fi
        "$host" "$work/input.ccoil" "${options[@]}" >"$work/archive.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/archive.o" "$work/source.o"
        # Only floating_index and mixed_index call the shared floating-point callee.
        readelf -rW "$work/archive.o" >"$work/relocs"
        grep -q " floating_index " "$work/relocs"
        grep -q " mixed_index " "$work/relocs"
        grep -q " joined_index " "$work/relocs"
        test "$(grep -c ' floating_product ' "$work/relocs")" -eq 2
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/direct_live_num.c tests/write_report.S "$work/archive.o"
        python3 -B - "${arch%+v}" "$work/run" <<'PYTHON'
import resource
import signal
import struct
import subprocess
import sys

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
arch, binary = sys.argv[1:]
run = [binary] if arch == "x86_64" else ["qemu-" + arch, binary]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
# Checked additions in numeric_index use MIR v9 (fits) and v15 (overflow).
# mixed_index checks addition at v3 before converting to float.
# joined_index checks v13 after the floating-point arms rejoin at phi v10.
# All bounds failures use v9 except guard_floating v8.
for cases, events, reason, site in [("ab", 123458, 1, 9), ("cd", 123458, 1, 15),
                                    ("jk", 123458, 1, 3), ("nop", 123458, 1, 13),
                                    ("eflmqr", 1234568, 5, 9),
                                    ("ghi", 1234568, 5, 8)]:
    for case in cases:
        for copy in "01":
            result = subprocess.run([*run, case + copy], capture_output=True, timeout=15)
            assert result.returncode == -trap, (arch, case, copy, result)
            assert result.stdout == struct.pack("<qqq", events, reason, site), (arch, case, copy, result)
PYTHON
    done
    echo "$arch numeric owner guards passed"
done
