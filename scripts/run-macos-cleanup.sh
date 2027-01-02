#!/usr/bin/env bash
# Throw C++ exceptions through the protected calls of a macOS object.
# Objects come from scripts/check-macho.sh. Run this on a Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
arch=$(uname -m)
# Optimized callers without frame pointers use other compact encodings.
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fomit-frame-pointer)
for name in graph buffer pair vector packed saves; do
    extra=()
    source=tests/${name}_cleanup.cpp
    if [[ $name == saves ]]; then source=tests/saved_registers.cpp; fi
    if [[ $name == pair ]]; then extra=(-DPAIR_INDIRECT); fi
    clang++ "${flags[@]}" ${extra[@]+"${extra[@]}"} "$source" \
        "target/macho-$arch-$name-cleanup.o" -o "target/check-$name-cleanup"
    "target/check-$name-cleanup"
    echo "$arch macOS $name cleanup passed"
done
