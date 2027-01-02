#!/usr/bin/env bash
# Run after build-library.sh. Write typed Windows objects that release their
# owners when an exception passes. scripts/run-windows-cleanup.sh runs them.
set -euo pipefail
cd "$(dirname "$0")/.."
fixtures=${ARMATURE_TYPED_FIXTURES:-target/typed-fixtures}
mkdir -p "$fixtures"
work=$(mktemp -d target/windows-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
flags=(-O2 -Wall -Wextra -Werror -Itarget -Iinterface)
library=(-Ltarget -larmature "-Wl,-rpath,$PWD/target")
cc -std=c11 "${flags[@]}" tests/typed_host.c "${library[@]}" -o "$work/host"
cc -std=c11 "${flags[@]}" tests/typed_vararg_unwind.c "${library[@]}" -o "$work/variadic"
cc -std=c11 "${flags[@]}" tests/typed_guard_cleanup.c "${library[@]}" -o "$work/guard"
c++ -std=c++17 "${flags[@]}" -DPAIR_GUARD_EMIT tests/pair_guard.cpp "${library[@]}" -o "$work/pair_guard"
c++ -std=c++17 "${flags[@]}" -DPRODUCER tests/typed_owners.cpp "${library[@]}" -o "$work/owners"

arch=x86_64-windows
objects=()
emit() {
    local output="$fixtures/$arch-unwind_$1.o"
    shift
    "$@" >"$output"
    objects+=("$output")
}
# Flag 2 adds unwind tables and cleanup, flag 3 also optimizes.
for mode in 2 3; do
    for group in throwing conditional pair_cleanup managed_pairs; do
        emit "$group-$mode" "$work/host" "$arch" "$mode" "$group"
    done
    emit "variadic-$mode" "$work/variadic" "$arch" "$mode"
    emit "guard_cleanup-$mode" "$work/guard" "$arch" "$mode" debug
    emit "pair_guard-$mode" "$work/pair_guard" "$arch" "$mode"
    for seed in 0 1 2 3; do
        emit "owners$seed-$mode" "$work/owners" "$arch" "$mode" "$seed"
    done
done
python3 -B tests/coff_cleanup.py "${objects[@]}"
