#!/usr/bin/env bash
# Read and write flat tuples with scalar and managed fields through Coil's wide lane runtime ABI.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
root=$(mktemp -d target/wide-lanes.XXXXXXXX)
trap 'rm -rf -- "$root"' EXIT
check_wide() {
    local fixture=$1
    local work="$root/$fixture"
    mkdir "$work"
    shift
    local selected names arch mode
    local -a ids flags defines
    selected=$(IFS=,; echo "$*")
    "${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
        "adapters/fixtures/$fixture.coil" -o "$work/$fixture.ccoil"
    names=$("$selector" --line-map "$work/lines" "$work/$fixture.ccoil" --select \
        "$selected" "$work/selected.cnmir")
    for arch in "${targets[@]}"; do
        for mode in normal optimized; do
            flags=()
            case "$fixture" in
                wide_builder|wide_rows|wide_owned|wide_nested|wide_strings|wide_multi|wide_full) flags+=(--defer queue_cleanup) ;;
            esac
            if [[ $mode == optimized ]]; then
                flags+=(--optimize --unwind-tables --line-map "$work/lines")
            fi
            "$emitter" "$arch" "$names" "$work/selected.cnmir" --coil-unwind panic "${flags[@]}" \
                >"$work/selected.o" 2>"$work/$mode-sites" || { cat "$work/$mode-sites" >&2; exit 1; }
            scripts/run-linux-fixture.sh "$arch" "$work/check" "tests/$fixture.c" "$work/selected.o"
            echo "$arch $mode $fixture passed"
        done
        cmp "$work/normal-sites" "$work/optimized-sites"
        if [[ $arch == x86_64 ]]; then cp "$work/selected.o" "$work/linux.o"; fi
    done
    python3 -B "testing/$fixture.py" "$emitter" "$work"

    # Compare with the real runtime using the toolkit's private Linux x64 ABI.
    if [[ $(uname -sm) == 'Linux x86_64' ]]; then
        "${COIL:-coil}" package --release --emit obj --root "${COIL_STDLIB:-../coil-stdlib/src}" \
            --fold-calls off --auto-par off "adapters/fixtures/$fixture.coil" -o "$work/program.o"
        libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
        cc "$work/program.o" "${libs[@]}" -o "$work/native"
        "$work/native" > "$work/expected"
        python3 testing/runtime_symbols.py "$work/program.o" "$@" > "$work/ids"
        mapfile -t ids < "$work/ids"
        objcopy --globalize-symbol=coil_native_len --globalize-symbol=coil_native_lane_index_wide \
            --globalize-symbol=coil_native_index --globalize-symbol=coil_native_host \
            --globalize-symbol=coil_native_cow_index --globalize-symbol=coil_native_cow_field \
            --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_rc \
            --globalize-symbol=coil_native_lane_push \
            --globalize-symbol=coil_native_lane_push_wide --globalize-symbol=coil_native_lane_store_wide \
            "${ids[@]/#/--globalize-symbol=}" "$work/program.o" "$work/exposed.o"
        objcopy "${ids[@]/#/--weaken-symbol=}" "$work/exposed.o" "$work/runtime.o"
        local index=0 name
        defines=()
        for name in "$@"; do
            defines+=("-D${name^^}=${ids[index++]}")
        done
        cc "${defines[@]}" tests/wide_bridge.S \
            "$work/runtime.o" "$work/linux.o" "${libs[@]}" -o "$work/mixed"
        "$work/mixed" > "$work/actual"
        diff -u "$work/expected" "$work/actual"
        echo "$fixture matched the native Coil runtime"
    fi
}

check_wide wide_lanes weight3 mix4 flag16
check_wide wide_writes append3 replace3 append16 replace16 copy4 expand
check_wide wide_alloc make3 make16 empty3
check_wide wide_builder build3 build16 build_twice collect3
check_wide wide_rows weight_at change_at flag_at mark_at change_field
check_wide wide_append_rows append_at append_field append_pair_at
check_wide wide_managed text_at number_at append_text replace_text append_alias first_of_two last_of_two value_of_two push16 tail16
check_wide wide_owned build_text build_alias build16 empty_text make_objects
check_wide wide_nested push_row set_row get_row push_field set_field
check_wide wide_strings set_row set_field
check_wide wide_multi set_pair set_twice
check_wide wide_full fill
