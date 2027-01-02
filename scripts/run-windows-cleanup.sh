#!/usr/bin/env bash
# Throw C++ exceptions through the protected calls of Windows objects and a
# JIT image. Pass the directories that export-windows-cleanup.sh and
# export-windows-unwind.sh filled. CC and CXX select other compilers and
# RUNNER a program that starts the results.
set -euo pipefail
graphs=$1/x86_64-windows-cleanup
typed=$2/x86_64-windows-unwind
cc=(${CC:-clang})
cxx=(${CXX:-clang++})
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Iinterface)
if [[ -z ${CXX:-} ]]; then
    # Clang uses Microsoft's headers here.
    flags+=(-D_CRT_SECURE_NO_WARNINGS -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH)
fi
run() {
    if [[ -n ${RUNNER:-} ]]; then "$RUNNER" "$@"; else "$@"; fi
}
"${cc[@]}" -O2 -c runtime/windows_jit.c -o "$graphs-runtime.obj"

graph() {
    local options=()
    if [[ $1 == pair ]]; then options=(-DPAIR_INDIRECT); fi
    "${cxx[@]}" "${flags[@]}" "${options[@]}" "tests/$1_cleanup.cpp" "$graphs-$1.o" -o "$graphs-$1.exe"
    run "$graphs-$1.exe"
    echo "Windows $1 cleanup passed"
}
image() {
    "${cxx[@]}" "${flags[@]}" tests/windows_jit_cleanup.cpp "$graphs-runtime.obj" -o "$graphs-image.exe"
    run "$graphs-image.exe" "$graphs-image.o"
}
groups() {
    local name mode source
    for name in "$@"; do
        case $name in
            pair_cleanup|pair_guard|guard_cleanup) source=tests/$name.cpp ;;
            variadic) source=tests/typed_vararg_unwind.cpp ;;
            *) source=tests/typed_$name.cpp ;;
        esac
        for mode in 2 3; do
            "${cxx[@]}" "${flags[@]}" -DPAIR_TYPED "$source" "$typed""_$name-$mode.o" -o "$typed""_$name-$mode.exe"
            run "$typed""_$name-$mode.exe"
        done
        echo "Windows typed $name passed"
    done
}
owners() {
    local seed mode
    "${cxx[@]}" "${flags[@]}" -c tests/typed_owners.cpp -o "$typed-owners.obj"
    for seed in 0 1 2 3; do
        for mode in 2 3; do
            "${cxx[@]}" "$typed-owners.obj" "$typed""_owners$seed-$mode.o" -o "$typed""_owners$seed-$mode.exe"
            run "$typed""_owners$seed-$mode.exe" "$mode" "$seed"
        done
    done
}
jobs=()
for name in graph buffer pair packed vector; do graph "$name" & jobs+=($!); done
image & jobs+=($!)
groups throwing conditional guard_cleanup pair_guard & jobs+=($!)
groups pair_cleanup managed_pairs variadic & jobs+=($!)
owners & jobs+=($!)
for job in "${jobs[@]}"; do wait "$job"; done
