#!/usr/bin/env bash
# Local guard elimination runs during typed input lowering, even with flags=0.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/range-guards.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Iinterface)
c++ "${flags[@]}" -DRANGE_GUARDS_EMIT -I"$lib" tests/range_guards.cpp \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    for mode in 0 1; do
        "$work/emit" "$arch" "$mode" > "$work/program.o"
        readelf -Wr "$work/program.o" > "$work/relocs"
        # Ten unsafe operations per width, each with its own reporter call.
        awk '$5 == "safe_report" { safe++ }
             $5 == "unsafe_report" { unsafe++ }
             END { if (safe || unsafe != 20) {
                 print "unexpected reporter counts: safe", safe+0, "unsafe", unsafe+0
                 exit 1
             } }' "$work/relocs"
        "${compiler[@]}" "${flags[@]}" -Wl,-z,text tests/range_guards.cpp "$work/program.o" \
            -o "$work/run"
        "${run[@]}" "$work/run"
        size -A "$work/program.o" | awk -v arch="$arch" -v mode="$mode" '$1 == ".text" {
            print arch, "flags=" mode, "range fixture code bytes", $2
        }'
    done
    echo "$arch masked I32 and I64 guards passed (plain and optimized)"
done
