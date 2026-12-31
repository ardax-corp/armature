#!/usr/bin/env bash
# Link the cross-compiled graphs with the destination's native C compiler.
set -euo pipefail
arch=$1
fixtures=$2
for group in switch reduction; do
    src=tests/switch_run.c
    if [[ $group == reduction ]]; then src=tests/vector_reductions.c; fi
    output="$fixtures/$arch-$group.exe"
    clang -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group.o" -o "$output"
    "$output"
    echo "$arch $group passed"
done
