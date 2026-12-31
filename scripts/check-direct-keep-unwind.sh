#!/usr/bin/env bash
# Recover the original compact-hook exception through generated x86-64 frames.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-keep-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/text_rows.coil -o "$work/input.ccoil"
hooks=(--typed --array-len test_length --array-replace test_replace --release test_release
       --retain-return test_retain --try-keep-text try_keep)
for mode in plain optimized; do
    flags=(--unwind-tables)
    if [[ $mode == optimized ]]; then flags+=(--optimize --debug-lines); fi
    "$host" "$work/input.ccoil" write_text x86_64 report "${hooks[@]}" "${flags[@]}" >"$work/check.o"
    c++ -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer \
        tests/direct_keep_unwind.cpp "$work/check.o" -o "$work/throw"
    "$work/throw"
done
echo 'x86_64 fallible text compaction unwinding passed'
