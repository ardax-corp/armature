#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. Other profiles are object-only.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-cache.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_cache.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/cache"
"$work/cache"
