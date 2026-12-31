#!/usr/bin/env bash
# Validate direct foreign calls against Coil declarations and C callers.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-ffi.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
cross=${1:-}

check() {
    local name=$1 roots=$2 arch
    shift 2
    local src=adapters/fixtures/$name.coil archive="$work/$name.ccoil"
    "${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off --allow-libc "$src" -o "$archive"
    for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
        local opts=("$roots" "$arch" --typed --optimize --debug-lines --unwind-tables "$@")
        "$host" "$archive" "${opts[@]}" >"$work/out.o"
        if [[ $arch == *-* && $name == extern_* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-$name.o"
        fi
        if [[ $name == extern32 && $arch != *-* ]]; then
            # The line must point past any conversions to the actual call.
            python3 - "$arch" "$work/out.o" <<'PYTHON'
import subprocess
import sys

arch, obj = sys.argv[1:]
def rows(option):
    return [s.split() for s in subprocess.check_output(["readelf", option, obj], text=True).splitlines()]

lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
         if len(r) >= 3 and r[0].endswith("extern32.coil") and r[1].isdigit()}
expected = {"copysignf": 11, "ldexpf": 16, "ilogbf": 21}
calls = {r[4]: int(r[0], 16) - (arch == "x86_64") for r in rows("-Wr")
         if len(r) >= 5 and r[4] in expected}
assert {name: lines[pc] for name, pc in calls.items()} == expected
PYTHON
        fi
        if [[ $arch == x86_64 ]]; then
            "$host" --source --root "$stdlib" "$src" "${opts[@]}" --allow-libc >"$work/source.o"
            cmp "$work/out.o" "$work/source.o"
            cc -std=c11 -O2 "tests/$name.c" "$work/out.o" -lm -o "$work/run"
            "$work/run"
        elif [[ $cross == --cross && $arch != *-* && $name != externs && $name != extern32 ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "tests/$name.c" "$work/out.o"
        fi
    done
    echo "$name direct typed FFI passed"
}
check externs weight --extern labs labs i64,i64 --extern fabs fabs f64,f64
check extern32 copy_sign,scale_two,exponent --extern copysignf copysignf f32,f32,f32 \
    --extern ldexpf ldexpf f32,f32,i32 --extern ilogbf ilogbf i32,f32
check extern_bool flag,word,negative --extern choose_flag read_byte bool,bool,i64 \
    --extern choose_word read_word i32,bool,i64 --extern test_double below_zero bool,f64
check extern_integers wrap_int8,wrap_int16,wrap_uint8,wrap_uint16,wrap_uint32,wrap_uint64 \
    --extern step_int8 step_int8 i8,i8 --extern step_int16 step_int16 i16,i16 \
    --extern step_uint8 step_uint8 u8,u8 --extern step_uint16 step_uint16 u16,u16 \
    --extern step_uint32 step_uint32 u32,u32 --extern step_uint64 step_uint64 u64,u64
check extern_void send_event --extern observe observe void,i64,f64 --extern signal_done signal_done void
check extern_ptr lookup,read_offset --allow-memory --extern offset_cell offset_cell ptr,ptr,i64 \
    --extern first_cell first_cell ptr --extern read_cell read_cell i32,ptr

reject() {
    local reason=$1
    shift
    if "$host" "$@" --typed >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid binding, expected $reason" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error"
}
reject 'unbound extern fabs' "$work/externs.ccoil" weight x86_64 --extern labs labs i64,i64
reject 'signature mismatch' "$work/extern_integers.ccoil" wrap_uint8 x86_64 --extern step_uint8 step_uint8 u8,i8
reject 'signature mismatch' "$work/extern32.ccoil" exponent x86_64 --extern ilogbf ilogbf i64,f32
reject 'requires --allow-memory' "$work/extern_ptr.ccoil" lookup x86_64 --extern offset_cell offset_cell ptr,ptr,i64
reject 'duplicate extern' "$work/externs.ccoil" weight x86_64 --extern labs f i64,i64 --extern fabs f f64,f64
reject 'conflicts with import' "$work/extern_bool.ccoil" flag x86_64 --extern choose_flag flag bool,bool,i64
