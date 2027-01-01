#!/usr/bin/env bash
# Read heterogeneous scalar tuples through Coil's wide lane runtime ABI.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
selector=target/archive-build/debug/armature-select
emitter=${ARMATURE_EMIT:-target/armature-emit}
targets=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then targets=(x86_64 aarch64 riscv64); fi
work=$(mktemp -d target/wide-lanes.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/wide_lanes.coil -o "$work/wide_lanes.ccoil"
names=$("$selector" --line-map "$work/lines" "$work/wide_lanes.ccoil" --select \
    weight3,mix4,flag16 "$work/reads.cnmir")
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then
            flags+=(--optimize --unwind-tables --line-map "$work/lines")
        fi
        "$emitter" "$arch" "$names" "$work/reads.cnmir" --coil-unwind panic "${flags[@]}" \
            >"$work/reads.o" 2>"$work/$mode-sites" || { cat "$work/$mode-sites" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/check" tests/wide_lanes.c "$work/reads.o"
        echo "$arch $mode wide lane reads passed"
    done
    cmp "$work/normal-sites" "$work/optimized-sites"
    if [[ $arch == x86_64 ]]; then cp "$work/reads.o" "$work/linux.o"; fi
done
python3 -B testing/wide_lanes.py "$emitter" "$work"

# Compare with the real runtime using the toolkit's private Linux x64 ABI.
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    "${COIL:-coil}" package --release --emit obj --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        --fold-calls off --auto-par off adapters/fixtures/wide_lanes.coil -o "$work/program.o"
    libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
    cc "$work/program.o" "${libs[@]}" -o "$work/native"
    "$work/native" > "$work/expected"
    python3 testing/runtime_symbols.py "$work/program.o" weight3 mix4 flag16 > "$work/ids"
    mapfile -t ids < "$work/ids"
    objcopy --globalize-symbol=coil_native_len --globalize-symbol=coil_native_lane_index_wide \
        "${ids[@]/#/--globalize-symbol=}" "$work/program.o" "$work/exposed.o"
    objcopy "${ids[@]/#/--weaken-symbol=}" "$work/exposed.o" "$work/runtime.o"
    cc "-DWEIGHT3=${ids[0]}" "-DMIX4=${ids[1]}" "-DFLAG16=${ids[2]}" tests/wide_bridge.S \
        "$work/runtime.o" "$work/linux.o" "${libs[@]}" -o "$work/mixed"
    "$work/mixed" > "$work/actual"
    diff -u "$work/expected" "$work/actual"
    echo "Wide lane reads matched the native Coil runtime"
fi
