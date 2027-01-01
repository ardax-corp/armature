#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. Compares compiled chains of
# checked arithmetic with an interpreter. Set ARMATURE_RANGE_ROUNDS or pass
# a first seed for a longer or different run.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-ranges.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$lib" -Iinterface -Iruntime tests/typed_ranges.c runtime/linux_jit.c \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/run"
"$work/run" "${1:-0}" "${ARMATURE_RANGE_ROUNDS:-40}"
