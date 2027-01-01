#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. Checks the closed text, leaf
# and group outputs, including inputs that must not become raw code.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-text.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_text.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/text"
"$work/text"
echo "x86_64 typed closed text, leaves and groups passed"
