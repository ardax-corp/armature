#!/usr/bin/env bash
# Resolve option declarations from the same archive, linking each provider once.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
work=$(mktemp -d target/option-imports.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT

check_options() {
    local source=$1 providers=$2 callers=$3 arch mode name failure
    local archive="$work/$source.ccoil"
    local -a names imports=() defines=() flags provider_mode caller_mode cases
    IFS=, read -ra names <<< "$providers"
    for name in "${names[@]}"; do imports+=(--import-option "$name"); done
    if [[ $source == lanes ]]; then defines+=(-DLANES); fi
    "${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
        "adapters/fixtures/$source.coil" -o "$archive"
    for arch in "${targets[@]}"; do
        for mode in normal optimized trapping; do
            flags=(--debug-lines --unwind-tables)
            provider_mode=(--coil-unwind provider_bail)
            caller_mode=(--coil-unwind product_bail)
            cases=(0)
            if [[ $mode != normal ]]; then flags+=(--optimize --jobs 2); fi
            if [[ $mode == trapping ]]; then
                provider_mode=(--coil-rc)
                caller_mode=(--coil-rc)
                if [[ $source == lanes ]]; then
                    provider_mode=(provider_trap --coil-rc --sites)
                    cases=(1 2)
                fi
            fi
            scripts/archive-object.sh "$archive" "$providers" "$arch" "$work/provider.o" \
                "${provider_mode[@]}" "${flags[@]}" 2>"$work/$mode-provider" || {
                    cat "$work/$mode-provider" >&2
                    exit 1
                }
            scripts/archive-object.sh "$archive" --closure "$callers" "$arch" "$work/caller.o" \
                "${caller_mode[@]}" "${imports[@]}" "${flags[@]}" 2>"$work/$mode-caller" || {
                    cat "$work/$mode-caller" >&2
                    exit 1
                }
            for failure in "${cases[@]}"; do
                scripts/run-linux-fixture.sh "$arch" "$work/run" "${defines[@]}" -DTRAPPING="$failure" \
                    tests/option_imports.c "$work/provider.o" "$work/caller.o"
            done
            echo "$arch $mode $source option imports passed"
        done
        cmp "$work/normal-provider" "$work/optimized-provider"
        cmp "$work/normal-caller" "$work/optimized-caller"
    done
}

check_options pairs choice,reading,maybe_flag chosen,read_or,flag_or
check_options lanes choice choice_or

selector=target/archive-build/debug/armature-select
"$selector" --option-bodies "$work/choice.cnmir" "$work/pairs.ccoil" --closure chosen \
    "$work/chosen.cnmir" option:@choice >"$work/reply"
[[ $(head -n 1 "$work/reply") == chosen ]]
tail -n +2 "$work/reply" >"$work/choice.imports"
python3 -B testing/option_imports.py target/armature-emit "$work"

# An arbitrary two-integer return is not evidence that the high word
# is releasable. Do not publish a caller if its provider fails validation.
for mode in unwind trapping; do
    runtime=(--coil-unwind product_bail)
    cleanup=(--defer queue_cleanup)
    if [[ $mode == trapping ]]; then
        runtime=(--coil-rc)
        cleanup=()
    fi
    if scripts/archive-object.sh "$work/pairs.ccoil" --closure distance x86_64 "$work/invalid.o" \
        "${runtime[@]}" --import-option integers 2>"$work/error"; then
        echo "accepted an arbitrary integer as an option tag" >&2
        exit 1
    fi
    [[ ! -e "$work/invalid.o" ]]
    grep -q 'unproven MIR option provider' "$work/error"

    # Interleave ordinary and option imports. Keep provider order independent
    # of both archive order and the declarations for ordinary borrowed calls.
    scripts/archive-object.sh "$work/pairs.ccoil" --closure chosen,distance,read_or \
        x86_64 "$work/mixed.o" "${runtime[@]}" "${cleanup[@]}" \
        --import-option reading --import-borrowed integers --import-option choice \
        --debug-lines --optimize --jobs 2
done
for provider in choice,choice values mark_word distance missing; do
    IFS=, read -ra items <<< "$provider"
    requests=()
    for item in "${items[@]}"; do requests+=("option:@$item"); done
    if "$selector" --option-bodies "$work/invalid-provider.cnmir" "$work/pairs.ccoil" \
        --closure chosen "$work/invalid-caller.cnmir" "${requests[@]}" >"$work/reply" 2>"$work/error"; then
        echo "accepted invalid option provider $provider" >&2
        exit 1
    fi
    [[ ! -s "$work/reply" && ! -e "$work/invalid-provider.cnmir" && ! -e "$work/invalid-caller.cnmir" ]]
done
