#!/usr/bin/env bash
# Plain coil fences are standalone programs. Mark partial examples as coil excerpt.
# An argument I/N runs the I-th of N shares of them.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
share=${1:-1/1}
mkdir -p target
dir=$(mktemp -d target/docs.XXXXXX)
for doc in README.md docs/*.md; do
    awk -v dir="$dir" -v doc="$(basename "$doc")" '
        /^```coil$/ { n += 1; path = dir "/" doc "-" n ".coil"; next }
        /^```$/ { path = ""; next }
        path { print > path }
    ' "$doc"
done
printf "coil --root src --root '${COIL_STDLIB:-../coil-stdlib/src}' %s\n" "$dir"/*.coil |
    awk -v i="${share%/*}" -v n="${share#*/}" 'NR % n == i % n' | scripts/run-checks.py
