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

# Compare panic maps for each object independently across optimization modes.
emit_unwind() {
    local archive=$1 roots=$2 object=$3 handler=$4
    shift 4
    scripts/archive-object.sh "$work/$archive.ccoil" --closure "$roots" "$arch" "$work/$object.o" \
        --coil-unwind "$handler" --debug-lines --unwind-tables "${flags[@]}" "$@" \
        2>"$work/$mode-$object" || { cat "$work/$mode-$object" >&2; exit 1; }
    readelf -SW "$work/$object.o" >"$work/sections"
    grep -Fq .debug_line "$work/sections"
    grep -Fq .eh_frame "$work/sections"
    if [[ $mode == optimized ]]; then
        cmp "$work/normal-$object" "$work/optimized-$object"
    fi
}

scalar_roots=word_mix,shifted,diagonal,amount_if
measure_roots=read_if,total
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        emit_unwind words "$scalar_roots" words product_bail
        emit_unwind runtime_words "$measure_roots" runtime_words product_bail
        scripts/run-linux-fixture.sh "$arch" "$work/run" tests/runtime_words.c \
            "$work/words.o" "$work/runtime_words.o"

        # Repeat with every wide call resolved by the linker. In particular,
        # total -> expanded -> scores spans three independent objects.
        emit_unwind words 'triple$words,three_doubles$words,four_doubles$words,packet$words' \
            scalar_provider provider_bail
        emit_unwind words "$scalar_roots" scalar_caller product_bail \
            --import-borrowed 'triple$words' --import-borrowed 'three_doubles$words' \
            --import-borrowed 'four_doubles$words' --import-borrowed 'packet$words'
        emit_unwind runtime_words 'reading$words,scores$words' provider provider_bail
        emit_unwind runtime_words 'expanded$words' middle middle_bail --import-borrowed 'scores$words'
        emit_unwind runtime_words "$measure_roots" caller product_bail \
            --import-borrowed 'reading$words' --import-borrowed 'expanded$words'
        # Wide and ordinary imports may be interleaved in any order.
        emit_unwind runtime_words combined combined product_bail \
            --import-borrowed 'expanded$words' --import-borrowed read_if
        scripts/run-linux-fixture.sh "$arch" "$work/split" -DSPLIT tests/runtime_words.c \
            "$work/scalar_provider.o" "$work/scalar_caller.o" "$work/provider.o" \
            "$work/middle.o" "$work/caller.o" "$work/combined.o"
    done
    # Execute the success paths under the trapping runtime ABI too.
    scripts/archive-object.sh "$work/words.ccoil" --closure "$scalar_roots" \
        "$arch" "$work/words.o" --coil-rc --optimize --unwind-tables
    scripts/archive-object.sh "$work/runtime_words.ccoil" --closure "$measure_roots" \
        "$arch" "$work/runtime_words.o" --coil-rc --optimize --unwind-tables
    scripts/run-linux-fixture.sh "$arch" "$work/trapping" -DTRAPPING tests/runtime_words.c \
        "$work/words.o" "$work/runtime_words.o"
    echo "$arch local and imported runtime scalar word returns and panic propagation passed"
done
