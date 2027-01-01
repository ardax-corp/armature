#!/usr/bin/env bash
# Watch a wide quotient and a loaded vector in separate suspended callers.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/debug-wide.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/debug_wide.coil -o "$work/emit"
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" >"$obj"
    "${LLVM_DWARFDUMP:-llvm-dwarfdump}" --verify "$obj"
    readelf --debug-dump=decodedline "$obj" >"$work/lines"
    awk '$1 ~ /debug_wide[.]coil$/ && $2 == 3 {division++}
         $1 ~ /debug_wide[.]coil$/ && $2 == 4 && division {call++}
         $1 ~ /debug_wide[.]coil$/ && $2 == 8 {vector++}
         END {exit !(division >= 2 && call && vector)}' "$work/lines"
    scripts/run-linux-fixture.sh "$arch" "$work/run" tests/debug_wide.c "$obj"
    if [[ $arch == x86_64 && ${CHECK_GDB:-0} == 1 ]]; then
        DEBUGINFOD_URLS= "${GDB:-gdb}" -nx -batch -ex 'break adjust' -ex run -ex bt \
            -ex up -ex 'info locals' -ex continue -ex up -ex 'info locals' \
            -ex 'disable 1' -ex 'break after_overwrite' -ex continue -ex 'up 2' -ex 'set language c' \
            -ex 'printf "i32x4 %lld %lld %lld %lld\n", (long long)lanes[0], (long long)lanes[1], (long long)lanes[2], (long long)lanes[3]' \
            "$work/run" >"$work/backtrace" 2>&1 || { cat "$work/backtrace" >&2; exit 1; }
        grep -E '^#1[[:space:]].*adjusted .*debug_wide[.]coil:4' "$work/backtrace"
        grep -E '^#2[[:space:]].*main ' "$work/backtrace"
        grep -E '^#2[[:space:]].*preserve .*debug_wide[.]coil:8' "$work/backtrace"
        grep -Fx 'i32x4 -17 123456789 -2147483648 2147483647' "$work/backtrace"
        # Match the unsigned decimal strings exactly. Numeric awk comparisons
        # would round away the low bits of these 128-bit quotients.
        awk '$1 == "bias" && $2 == "=" {bias[++n] = $3}
             $1 == "quotient" && $2 == "=" {q[++m] = $3}
             END {exit !(n == 2 && bias[1] == 3 && bias[2] == 9 && m == 2 &&
                         q[1] ~ /^9671406556917033397652156$/ &&
                         q[2] ~ /^170141183460469231750134047789593657599$/)}' "$work/backtrace" || {
            cat "$work/backtrace" >&2
            exit 1
        }
    fi
    echo "$arch mapped I128 and I32x4 callbacks passed"
done
