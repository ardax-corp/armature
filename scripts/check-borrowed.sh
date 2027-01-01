#!/usr/bin/env bash
# Check separate objects and independent unwind tables for borrowed calls.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
selector=target/archive-build/debug/armature-select
work=$(mktemp -d target/borrowed.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/products.coil -o "$work/products.ccoil"
"$selector" "$work/products.ccoil" --closure pick "$work/pick.cnmir" \
    borrowed:@enabled borrowed:@ordinate borrowed:@element >"$work/reply"
[[ $(head -n 1 "$work/reply") == pick ]]
tail -n +2 "$work/reply" >"$work/pick.imports"
python3 -B testing/borrowed.py target/armature-emit "$work"
# Reject owning twins, managed results and pairs before publishing any MIR.
for provider in 'append_point$own' origin point_words missing; do
    if "$selector" "$work/products.ccoil" --closure pick "$work/invalid.cnmir" \
        "borrowed:@$provider" >"$work/reply" 2>"$work/error"; then
        echo "accepted invalid borrowed provider $provider" >&2
        exit 1
    fi
    [[ ! -e "$work/invalid.cnmir" && ! -s "$work/reply" ]]
done
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        scripts/archive-object.sh "$work/products.ccoil" enabled,ordinate,element "$arch" \
            "$work/provider.o" --coil-unwind provider_bail --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-provider" || { cat "$work/$mode-provider" >&2; exit 1; }
        scripts/archive-object.sh "$work/products.ccoil" --closure pick "$arch" "$work/pick.o" \
            --coil-unwind product_bail --import-borrowed enabled --import-borrowed ordinate \
            --import-borrowed element --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-pick" || { cat "$work/$mode-pick" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/borrowed" tests/borrowed.c "$work/pick.o" "$work/provider.o"
        echo "$arch $mode borrowed calls passed"
    done
    cmp "$work/normal-provider" "$work/optimized-provider"
    cmp "$work/normal-pick" "$work/optimized-pick"

    # Keep two callees local to the closure. Check the same call contract
    # with parallel compilation and deferred cleanup enabled.
    scripts/archive-object.sh "$work/products.ccoil" element "$arch" "$work/element.o" \
        --coil-unwind provider_bail --optimize --unwind-tables
    scripts/archive-object.sh "$work/products.ccoil" --closure pick "$arch" "$work/partial.o" \
        --coil-unwind product_bail --defer queue_cleanup --import-borrowed element \
        --jobs 2 --optimize --unwind-tables --debug-lines
    scripts/run-linux-fixture.sh "$arch" "$work/partial" -DELEMENT_ONLY tests/borrowed.c \
        "$work/partial.o" "$work/element.o"
    echo "$arch mixed local and borrowed calls passed"
done
