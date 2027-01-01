#!/usr/bin/env bash
# Run the full lane host against independently compiled option producers.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
work=$(mktemp -d target/option-transfers.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/lanes.coil -o "$work/lanes.ccoil"

# The first two providers return retained words, the last two raw payloads.
# Keep forward_choice and forward_positive in the caller's dependency closure.
providers=choice,choice_or_none,positive_value,adjusted
callers=choice_or,sum_pair,weighted,fraction,make_pairs,make_options,append_pair,replace_pair
callers+=,build_pairs,collect_pairs,maybe_pairs,save_pairs,save_options,build_line,save_line
callers+=,save_table,refresh_table,matches_choice,update_matches,clear_cell,reset_table,schedule
callers+=,select_choices,gather_choices,collect_options,collect_adjusted
imports=(--import-option choice --import-option choice_or_none
         --import-option positive_value --import-option adjusted)

for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=(--coil-unwind panic --defer queue_cleanup --unwind-tables --debug-lines)
        if [[ $mode == optimized ]]; then flags+=(--optimize --jobs 2); fi
        scripts/archive-object.sh "$work/lanes.ccoil" "$providers" "$arch" "$work/providers.o" \
            "${flags[@]}" 2>"$work/$mode-providers" || { cat "$work/$mode-providers" >&2; exit 1; }
        scripts/archive-object.sh "$work/lanes.ccoil" --closure "$callers" "$arch" "$work/callers.o" \
            "${flags[@]}" "${imports[@]}" 2>"$work/$mode-callers" || { cat "$work/$mode-callers" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/lanes" tests/lanes.c "$work/providers.o" "$work/callers.o"
        echo "$arch $mode imported option transfers passed"
    done
    cmp "$work/normal-providers" "$work/optimized-providers"
    cmp "$work/normal-callers" "$work/optimized-callers"
done

python3 -B testing/option_transfers.py target/armature-emit "$work"
