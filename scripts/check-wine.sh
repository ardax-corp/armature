#!/usr/bin/env bash
# Run the fixtures of the Windows CI job on Linux, with MinGW and Wine.
# Expects them in target/, see ci.yml for the scripts that write them.
# Not covered: Microsoft's C++ runtime and the real loader and unwinder.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p target
work=$(mktemp -d "$PWD/target/wine.XXXXXXXX")
export WINEPREFIX=$work/prefix
cleanup() {
    # The server keeps writing to the prefix for some seconds after the last program.
    "$RUNNER" --stop || true
    rm -rf -- "$work"
}
export CC="x86_64-w64-mingw32-gcc -static" CXX="x86_64-w64-mingw32-g++-posix -static"
export RUNNER=scripts/run-wine.sh
trap cleanup EXIT

check() {
    local name=$1
    shift
    "$@" -o "$work/$name.exe"
    "$RUNNER" "$work/$name.exe"
    echo "$name passed under Wine"
}
check windows $CC -O2 -funwind-tables tests/windows.c
check jit $CC -O2 -funwind-tables tests/windows_jit.c runtime/windows_jit.c -ldbghelp
check lifetimes $CC -O2 -Iruntime tests/jit_faults.c target/windows-lifetimes.obj \
    -lntdll -luserenv -lws2_32 -ldbghelp
check data $CC -O2 -DNATIVE_TEST tests/data.c target/x86_64-windows-data.o
check precision $CC -O2 tests/precision.c target/x86_64-windows-precision.o
# Wine's own DbgHelp reads the PDB.
check debug $CC -O2 tests/windows_debug.c -ldbghelp
# The traced function calls back into a program of this name.
check windows-trace $CC -O2 -funwind-tables tests/windows_value_trace.c -ldbghelp
check atomics $CXX -std=c++17 -O2 tests/platform_atomics.cpp \
    target/graph-fixtures/x86_64-windows-atomic{-calls,s}.o
scripts/run-graph-fixtures.sh x86_64-windows target/graph-fixtures
scripts/run-typed-records.sh x86_64-windows target/typed-fixtures
echo "typed fixtures passed under Wine"
scripts/run-windows-cleanup.sh target/graph-fixtures target/typed-fixtures
echo "exception cleanup passed under Wine"
