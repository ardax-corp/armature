#!/usr/bin/env bash
# Verify mixed option ownership across separately compiled Linux objects.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
work=$(mktemp -d target/mixed-imports.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/lanes.coil -o "$work/lanes.ccoil"

for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        for prefix in plain- ""; do
            flags=(--coil-unwind panic --defer queue_cleanup --mixed-pairs private_ --unwind-tables)
            if [[ $mode == optimized ]]; then flags+=(--optimize --jobs 2); fi
            if [[ -z $prefix ]]; then flags+=(--debug-lines); fi

            # Only the leaf crosses the object boundary. Its forwarder is local
            # to the builder and comparison and must propagate the mask.
            scripts/archive-object.sh "$work/lanes.ccoil" mixed_choice "$arch" \
                "$work/${prefix}provider.o" "${flags[@]}" --export-mixed mixed_choice \
                2>"$work/$mode-${prefix}provider" || { cat "$work/$mode-${prefix}provider" >&2; exit 1; }
            scripts/archive-object.sh "$work/lanes.ccoil" --closure gather_mixed,matches_mixed "$arch" \
                "$work/${prefix}caller.o" "${flags[@]}" --import-mixed mixed_choice \
                2>"$work/$mode-${prefix}caller" || { cat "$work/$mode-${prefix}caller" >&2; exit 1; }
            scripts/run-linux-fixture.sh "$arch" "$work/${prefix}mixed-imports" tests/mixed_pairs.c \
                "$work/${prefix}provider.o" "$work/${prefix}caller.o"
        done
        cmp "$work/$mode-plain-provider" "$work/$mode-provider"
        cmp "$work/$mode-plain-caller" "$work/$mode-caller"
        python3 -B testing/mixed_imports.py "$work" "$arch"
        echo "$arch $mode mixed option imports passed with and without debug lines"
    done
    cmp "$work/normal-provider" "$work/optimized-provider"
    cmp "$work/normal-caller" "$work/optimized-caller"
done

python3 -B testing/mixed_rejections.py target/armature-emit "$work"
