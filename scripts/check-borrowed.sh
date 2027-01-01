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
provider=point_words,both_scaled,active_words
caller=flipped_words,point_sum,active_or
"$selector" "$work/products.ccoil" --closure "$caller" "$work/pairs.cnmir" \
    borrowed:@point_words borrowed:@both_scaled borrowed:@active_words >"$work/reply"
[[ $(head -n 1 "$work/reply") == "$caller" ]]
tail -n +2 "$work/reply" >"$work/pairs.imports"
python3 -B testing/borrowed.py target/armature-emit "$work"
# Reject owning twins and managed results before publishing any MIR.
for invalid in 'append_point$own' origin missing; do
    if "$selector" "$work/products.ccoil" --closure pick "$work/invalid.cnmir" \
        "borrowed:@$invalid" >"$work/reply" 2>"$work/error"; then
        echo "accepted invalid borrowed provider $invalid" >&2
        exit 1
    fi
    [[ ! -e "$work/invalid.cnmir" && ! -s "$work/reply" ]]
done
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/pairs.coil -o "$work/scalars.ccoil"
# A type signature alone cannot justify releasing a returned option tag.
if scripts/archive-object.sh "$work/scalars.ccoil" --closure chosen x86_64 "$work/invalid.o" \
    --coil-unwind product_bail --import-borrowed choice 2>"$work/error"; then
    echo "accepted release of an unverified option tag" >&2
    exit 1
fi
[[ ! -e "$work/invalid.o" ]]
grep -q 'unproven MIR option tag' "$work/error"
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
        # Each object imports from the other. Resolve symbols only at link time.
        scripts/archive-object.sh "$work/products.ccoil" --closure "$provider" "$arch" \
            "$work/fields.o" --coil-unwind provider_bail --import-borrowed flipped_words \
            --unwind-tables --debug-lines "${flags[@]}" 2>"$work/$mode-fields" || {
                cat "$work/$mode-fields" >&2
                exit 1
            }
        scripts/archive-object.sh "$work/products.ccoil" --closure "$caller" "$arch" \
            "$work/pairs.o" --coil-unwind product_bail --import-borrowed point_words \
            --import-borrowed both_scaled --import-borrowed active_words --jobs 2 \
            --unwind-tables --debug-lines "${flags[@]}" 2>"$work/$mode-pairs" || {
                cat "$work/$mode-pairs" >&2
                exit 1
            }
        scripts/archive-object.sh "$work/scalars.ccoil" swap_flags,integers,flagged_number \
            "$arch" "$work/scalars.o" --coil-unwind provider_bail "${flags[@]}"
        scripts/archive-object.sh "$work/scalars.ccoil" --closure check_flags,distance,number_flag \
            "$arch" "$work/read.o" --coil-unwind product_bail --import-borrowed swap_flags \
            --import-borrowed integers --import-borrowed flagged_number "${flags[@]}"
        scripts/run-linux-fixture.sh "$arch" "$work/check-pairs" tests/borrowed_pairs.c \
            "$work/fields.o" "$work/pairs.o" "$work/scalars.o" "$work/read.o"
        echo "$arch $mode borrowed pair calls passed"
        echo "$arch $mode borrowed calls passed"
    done
    cmp "$work/normal-fields" "$work/optimized-fields"
    cmp "$work/normal-pairs" "$work/optimized-pairs"
    cmp "$work/normal-provider" "$work/optimized-provider"
    cmp "$work/normal-pick" "$work/optimized-pick"

    # Trapping calls keep separate two-argument handlers and site tables.
    scripts/archive-object.sh "$work/products.ccoil" enabled,ordinate,element,active_words \
        "$arch" "$work/provider.o" provider_trap --coil-rc --sites --optimize --unwind-tables \
        2>"$work/provider.sites" || { cat "$work/provider.sites" >&2; exit 1; }
    scripts/archive-object.sh "$work/products.ccoil" --closure pick,active_or "$arch" \
        "$work/caller.o" caller_trap --coil-rc --sites --optimize --unwind-tables --debug-lines \
        --import-borrowed enabled --import-borrowed ordinate --import-borrowed element \
        --import-borrowed active_words 2>"$work/caller.sites" || { cat "$work/caller.sites" >&2; exit 1; }
    grep -q '^4 2 ' "$work/provider.sites"
    grep -q '^3 1 ' "$work/caller.sites"
    for failure in 1 2; do
        scripts/run-linux-fixture.sh "$arch" "$work/trapping" -DTRAPPING="$failure" \
            tests/borrowed.c "$work/caller.o" "$work/provider.o"
    done
    echo "$arch trapping scalar and pair imports passed"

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
