#!/usr/bin/env bash
# Build each target on the x86-64 Linux host. Inspect a running ELF leaf in GDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/debug-locals.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/debug_locals.coil -o "$work/emit"

dwarfdump=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for arch in x86_64 aarch64 riscv64 x86_64-macos aarch64-macos; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" >"$obj"
    test -s "$obj"
    if command -v "$dwarfdump" >/dev/null; then
        "$dwarfdump" --verify "$obj"
    fi
    case "$arch" in
        x86_64) reg=5 ;;
        aarch64) reg=0 ;;
        riscv64) reg=10 ;;
        *-macos) continue ;;
    esac
    readelf --debug-dump=info "$obj" >"$work/info"
    [[ $(grep -c DW_TAG_lexical_block "$work/info") == 2 ]]
    [[ $(grep -c DW_TAG_variable "$work/info") == 3 ]]
    grep -Eq "DW_OP_regx: $reg([^0-9]|$)" "$work/info"
    grep -Eq 'DW_AT_const_value.*[ :](0x)?7$' "$work/info"
done

cc -O0 -x c - -x none "$work/x86_64.o" -o "$work/run" <<'C'
#include <stdint.h>
extern int64_t plus_seven(int64_t);
int main(void) { return plus_seven(35) != 42; }
C
cat >"$work/inspect.gdb" <<'GDB'
set disable-randomization off
set pagination off
set language c
break *plus_seven
run
printf "input=%lld increment=%lld\n", incoming, increment
stepi
printf "result=%lld\n", result
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/inspect.gdb" "$work/run" >"$work/locals"
grep -Fx 'input=35 increment=7' "$work/locals"
grep -Fx 'result=42' "$work/locals"
grep -q 'exited normally' "$work/locals"
echo "ELF and Mach-O local variable emission and native GDB checks passed"
