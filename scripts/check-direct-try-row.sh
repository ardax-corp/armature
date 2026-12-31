#!/usr/bin/env bash
# Fallible hooks on owned row reads must release before reporting failure.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-try-row.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/direct_returned.coil
"${COIL:-coil}" compile --root "$stdlib" --fold-calls off --auto-par off "$src" -o "$work/input.ccoil"
roots=returned_size,returned_at,returned_first
base=(--typed --array-len test_length --array-borrow test_borrow --retain-return test_retain
      --release test_release)
if "$host" "$work/input.ccoil" "$roots" x86_64 "${base[@]}" --array-read test_read \
    --share-row test_share --try-share-row try_share >"$work/bad.o" 2>"$work/error"; then
    echo "Accepted conflicting share hooks" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -Fq 'cannot be combined' "$work/error" || { cat "$work/error" >&2; exit 1; }
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for mode in all share both length read; do
        hooks=("${base[@]}")
        defines=()
        case $mode in
            all|share) hooks+=(--try-share-row try_share) ;;
            *) hooks+=(--share-row test_share) ;;
        esac
        case $mode in
            read|share) defines+=(-DPLAIN_LENGTH) ;;
            *) hooks+=(--try-row-len try_length) ;;
        esac
        case $mode in
            length|share) defines+=(-DPLAIN_READ) ;;
            *) hooks+=(--try-row-read try_read) ;;
        esac
        # When both reads are declared, try_read must take precedence.
        if [[ $mode != read ]]; then hooks+=(--array-read test_read); fi
        for flags in 0 3; do
            opts=("$roots" "$arch" report "${hooks[@]}")
            if [[ $flags == 3 ]]; then opts+=(--optimize --debug-lines --unwind-tables); fi
            "$host" "$work/input.ccoil" "${opts[@]}" >"$work/check.o"
            if [[ $arch == x86_64 ]]; then
                "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
                cmp "$work/check.o" "$work/source.o"
            fi
            if [[ $arch == *-* ]]; then
                if [[ $mode == all && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$work/check.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_try_row-$flags.o"
                fi
                continue
            fi
            if [[ $arch != x86_64 && ${1:-} != --cross ]]; then continue; fi
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/check" tests/direct_try_row.c \
                tests/write_report.S "$work/check.o" -DCHECK_FAILURES "${defines[@]}"
            python3 -B - "${arch%+v}" "$work/check" "$mode" "$flags" <<'PYTHON'
from collections import Counter
import resource
import signal
import struct
import subprocess
import sys

arch, binary, mode, flags = sys.argv[1:]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
run = [binary] if arch == "x86_64" else ["qemu-" + arch, binary]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
# Outer fetch fails before acquiring a row. Terminal bounds and helper
# failures report the read's own MIR destination after the final release.
cases = {"a": (1, 5, 2), **dict.fromkeys("bcd", (1234568, 5, 6))}
if mode not in ("read", "share"):
    cases["e"] = (1234568, 0, 5)
    cases.update(dict.fromkeys("fgh", (1234568, 0, 6)))
if mode not in ("length", "share"):
    cases.update(dict.fromkeys("ijk", (12345678, 0, 6)))
if mode in ("share", "all"):
    # Only the original owner exists. The site is the transfer retain.
    cases["l"] = (12345, 0, 6)
    cases.update(dict.fromkeys("mn", (12345, 0, 7)))
for case, expected in cases.items():
    for copy in "01":
        result = subprocess.run([*run, case + copy], capture_output=True, timeout=15)
        assert result.returncode == -trap, (arch, mode, case, result)
        assert result.stdout == struct.pack("<qqq", *expected), (arch, mode, case, expected, result)

if flags == "3":
    def rows(option):
        return map(str.split, subprocess.check_output(["readelf", option, binary + ".o"], text=True).splitlines())

    lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
             if len(r) >= 3 and r[0].endswith("direct_returned.coil") and r[1].isdigit()}
    share = "try_share" if mode in ("all", "share") else "test_share"
    length = "test_length" if mode in ("read", "share") else "try_length"
    read = "test_read" if mode in ("length", "share") else "try_read"
    names = {"test_share", "try_share", "test_length", "test_read", "try_length", "try_read"}
    calls = Counter((r[4], lines.get(int(r[0], 16) - (arch == "x86_64")))
                    for r in rows("-Wr") if len(r) >= 5 and r[4] in names and
                    r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"})
    assert calls == Counter([("test_length", 5), (length, 10), (length, 15), (length, 20),
                             (read, 15), (read, 20), (share, 10), (share, 15), (share, 20)]), (arch, mode, calls)
PYTHON
        done
    done
    echo "$arch fallible owned-row checks passed"
done
