#!/usr/bin/env bash
# Run after scripts/build-library.sh on a supported Linux host.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/closed-text.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface -Iruntime \
    examples/closed_text.c runtime/linux_jit.c -Ltarget -larmature \
    -Wl,-rpath,'$ORIGIN/..' -o "$work/demo"
"$work/demo"
