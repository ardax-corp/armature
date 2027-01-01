#!/usr/bin/env bash
# Compile Coil's actual math::atan dependency and scalar snapshot reads.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-frozen.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/frozen.coil
roots=frozen_bias,frozen_scale,frozen_enabled,frozen_atan
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$work/read.ccoil"
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off --allow-libc \
    adapters/fixtures/statics.coil -o "$work/write.ccoil"

reject() {
    local reason=$1
    shift
    if "$host" "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "unexpected success with $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -q -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject 'requires --typed' "$work/read.ccoil" "$roots" x86_64 --freeze-statics
reject 'compiled .ccoil archive' --source "$src" "$roots" x86_64 --typed --freeze-statics
reject 'LoadStatic' "$work/read.ccoil" frozen_scale x86_64 --typed
# magnitude only reads counter, but unselected functions write it.
reject 'mutable static slot' "$work/write.ccoil" magnitude x86_64 --typed --freeze-statics
reject 'write to static slot' "$work/write.ccoil" reset_to x86_64 --typed --freeze-statics

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for mode in plain optimized; do
        opts=(--typed --freeze-statics)
        if [[ $mode == optimized ]]; then opts+=(--optimize --debug-lines --unwind-tables --jobs 2); fi
        "$host" "$work/read.ccoil" "$roots" "$arch" "${opts[@]}" >"$work/out.o"
        test -s "$work/out.o"
        if [[ $arch == *-* ]]; then continue; fi
        nm -u "$work/out.o" >"$work/undefined"
        test ! -s "$work/undefined"
        if [[ $mode == optimized ]]; then
            readelf -wL "$work/out.o" >"$work/lines"
            for line in 12 17 22 27; do
                grep -Eq "frozen[.]coil[[:space:]]+$line[[:space:]]" "$work/lines"
            done
        fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/frozen.c "$work/out.o"
        fi
    done
    echo "$arch typed scalar snapshots passed"
done

"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off \
    adapters/fixtures/exp_tables.coil -o "$work/tables.ccoil"
reject 'scalar static slot' "$work/tables.ccoil" frozen_lookup x86_64 --typed --freeze-statics
reject 'table prefix' "$work/tables.ccoil" frozen_lookup x86_64 --typed --freeze-tables '1,bad'
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for mode in plain optimized; do
        opts=(--typed --freeze-tables example_ --libm)
        if [[ $mode == optimized ]]; then opts+=(--optimize --debug-lines --unwind-tables --jobs 2); fi
        "$host" "$work/tables.ccoil" frozen_lookup,frozen_exp "$arch" "${opts[@]}" >"$work/out.o"
        test -s "$work/out.o"
        if [[ $arch == *-* ]]; then continue; fi
        nm "$work/out.o" >"$work/symbols"
        test "$(grep -Ec ' R example_[0-9]+$' "$work/symbols")" = 3
        if [[ $mode == optimized ]]; then
            readelf -wL "$work/out.o" >"$work/lines"
            test "$(grep -Ec 'exp_tables[.]coil[[:space:]]+8[[:space:]]' "$work/lines")" -ge 2
        fi
        if [[ $arch == x86_64 ]]; then
            cc -O2 -Wall -Wextra -Werror tests/exp_tables.c "$work/out.o" -lm -o "$work/compare"
            "$work/compare"
        fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" -DFREESTANDING tests/exp_tables.c "$work/out.o"
        fi
    done
    echo "$arch typed array snapshots passed"
done

# The reporter exits before the terminal trap so an accidental raw load
# (including a hardware fault) fails this check.
"$host" "$work/tables.ccoil" frozen_lookup x86_64 report --typed --freeze-tables bounds_ \
    --optimize --debug-lines >"$work/checked.o"
cc -O2 -Wall -Werror -x c - -x none "$work/checked.o" -o "$work/bounds" <<'C'
#include <stdlib.h>
extern long long frozen_lookup(long long);
long long report(long long reason, long long site) {
    _Exit(reason == 5 && site >= 0 ? 0 : 2);
}
int main(int argc, char **argv) {
    if (argc != 2) return 1;
    frozen_lookup(strtoll(argv[1], 0, 10));
    return 3;
}
C
for index in -9223372036854775808 -1 4 9223372036854775807; do
    "$work/bounds" "$index"
done
