#!/usr/bin/env bash
# Exercise scalar $words results with Coil's native context and panic ABI.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
work=$(mktemp -d target/runtime-words.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for name in words runtime_words; do
    "${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
        "adapters/fixtures/$name.coil" -o "$work/$name.ccoil"
done
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        for name in words runtime_words; do
            roots=word_mix,shifted,diagonal,amount_if
            if [[ $name == runtime_words ]]; then roots=read_if,total; fi
            scripts/archive-object.sh "$work/$name.ccoil" --closure "$roots" "$arch" "$work/$name.o" \
                --coil-unwind product_bail --debug-lines --unwind-tables "${flags[@]}" \
                2>"$work/$mode-$name" || { cat "$work/$mode-$name" >&2; exit 1; }
            readelf -SW "$work/$name.o" >"$work/sections"
            grep -Fq .debug_line "$work/sections"
            grep -Fq .eh_frame "$work/sections"
        done
        scripts/run-linux-fixture.sh "$arch" "$work/run" tests/runtime_words.c \
            "$work/words.o" "$work/runtime_words.o"
    done
    # The trapping runtime entry also needs the target's double-result ABI.
    scripts/archive-object.sh "$work/runtime_words.ccoil" --closure read_if,total \
        "$arch" "$work/trapping.o" --coil-rc --optimize --unwind-tables
    test -s "$work/trapping.o"
    cmp "$work/normal-words" "$work/optimized-words"
    cmp "$work/normal-runtime_words" "$work/optimized-runtime_words"
    echo "$arch runtime scalar word returns and panic propagation passed"
done
