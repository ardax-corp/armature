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
emit_runtime() {
    local archive=$1 roots=$2 object=$3 handler=$4
    local runtime=(--coil-unwind "$handler")
    if [[ $mode == trapping ]]; then runtime=(--coil-rc); fi
    shift 4
    scripts/archive-object.sh "$work/$archive.ccoil" --closure "$roots" "$arch" "$work/$object.o" \
        "${runtime[@]}" --debug-lines --unwind-tables "${flags[@]}" "$@" \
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
    for mode in normal optimized trapping; do
        flags=()
        defines=()
        if [[ $mode != normal ]]; then flags+=(--optimize); fi
        if [[ $mode == trapping ]]; then defines+=(-DTRAPPING); fi
        emit_runtime words "$scalar_roots" words product_bail
        emit_runtime runtime_words "$measure_roots" runtime_words product_bail
        scripts/run-linux-fixture.sh "$arch" "$work/$mode-run" "${defines[@]}" tests/runtime_words.c \
            "$work/words.o" "$work/runtime_words.o"

        # Repeat with every wide call resolved by the linker. In particular,
        # total -> expanded -> scores spans three independent objects.
        emit_runtime words 'triple$words,three_doubles$words,four_doubles$words,packet$words' \
            scalar_provider provider_bail
        emit_runtime words "$scalar_roots" scalar_caller product_bail \
            --import-borrowed 'triple$words' --import-borrowed 'three_doubles$words' \
            --import-borrowed 'four_doubles$words' --import-borrowed 'packet$words'
        emit_runtime runtime_words 'reading$words,scores$words' provider provider_bail
        emit_runtime runtime_words 'expanded$words' middle middle_bail --import-borrowed 'scores$words'
        emit_runtime runtime_words "$measure_roots" caller product_bail \
            --import-borrowed 'reading$words' --import-borrowed 'expanded$words'
        # Wide and ordinary imports may be interleaved in any order.
        emit_runtime runtime_words combined combined product_bail \
            --import-borrowed 'expanded$words' --import-borrowed read_if
        scripts/run-linux-fixture.sh "$arch" "$work/$mode-split" -DSPLIT "${defines[@]}" tests/runtime_words.c \
            "$work/scalar_provider.o" "$work/scalar_caller.o" "$work/provider.o" \
            "$work/middle.o" "$work/caller.o" "$work/combined.o"
    done
    # With no panic hook, a malformed Measure must trap at
    # its missing second field, even across the three-object call chain.
    python3 -B - "$arch" "$work/trapping-run" "$work/trapping-split" <<'PYTHON'
import resource
import signal
import subprocess
import sys

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
arch = sys.argv[1]
runner = [] if arch == "x86_64" else ["qemu-" + arch]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
for binary in sys.argv[2:]:
    for caller in ("read_if", "total"):
        result = subprocess.run([*runner, binary, caller], capture_output=True)
        assert result.returncode == -trap, result
PYTHON
    echo "$arch local and imported runtime scalar word returns, traps and panic propagation passed"
done
