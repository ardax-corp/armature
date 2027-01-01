#!/usr/bin/env bash
# AOT counterpart to check-jit-panic.sh. Requires the shared Armature library.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
work=$(mktemp -d target/aot-panic.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
arch=$(uname -m)
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Iinterface -Iadapters)

# Keep the two generated Coil runtimes in separate processes.
c++ "${flags[@]}" -DPANIC_EMIT -Itarget tests/aot_panic.cpp tests/jit_panic.cpp \
    -Ltarget -larmature -o "$work/emit"
"$coil" package --root "$stdlib" --emit shared --fold-calls off \
    testing/panic_values.coil -o "$work/libpanic_values.so"
c++ "${flags[@]}" -DPANIC_AOT -fPIE -I"$work" -fasynchronous-unwind-tables \
    -fomit-frame-pointer -c tests/jit_panic.cpp -o "$work/host.o"

for mode in plain optimized; do
    LD_LIBRARY_PATH="$PWD/target${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$work/emit" "$arch" "$mode" > "$work/program.o"
    c++ -pie -Wl,-z,text "$work/host.o" "$work/program.o" -L"$work" -lpanic_values \
        -o "$work/test"
    LD_LIBRARY_PATH="$work${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$work/test" 2>"$work/log" || {
        cat "$work/log" >&2; exit 1
    }
    for site in retain write read; do
        [[ $(grep -cF "panic: $site failed" "$work/log") == 1 ]] || {
            cat "$work/log" >&2; exit 1
        }
    done
done
