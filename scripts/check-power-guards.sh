#!/usr/bin/env bash
# Inspect checked powers before and after optional graph optimization.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/power-guards.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Iinterface)
c++ "${flags[@]}" -DPOWER_GUARDS_EMIT -I"$lib" tests/power_guards.cpp \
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
        # Five unsafe powers per scalar width plus two wide powers, each with its own reporter call.
        awk '$5 == "unused_power" { safe++ }
             $5 == "report_power" { unsafe++ }
             END { if (safe || unsafe != 12) {
                 print "unexpected reporter counts: safe", safe+0, "unsafe", unsafe+0
                 exit 1
             } }' "$work/relocs"
        "${compiler[@]}" "${flags[@]}" -Wl,-z,text tests/power_guards.cpp "$work/program.o" \
            -o "$work/run"
        "${run[@]}" "$work/run"
        size -A "$work/program.o" | awk -v arch="$arch" -v mode="$mode" '$1 == ".text" {
            print arch, "flags=" mode, "power fixture code bytes", $2
        }'
    done
    echo "$arch checked power guards passed (plain and optimized)"
done
