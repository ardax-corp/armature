#!/usr/bin/env bash
# Plain coil fences are standalone programs. Mark partial examples as coil excerpt.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
dir=$(mktemp -d target/docs.XXXXXX)
for doc in README.md docs/*.md; do
    awk -v dir="$dir" -v doc="$(basename "$doc")" '
        /^```coil$/ { n += 1; path = dir "/" doc "-" n ".coil"; next }
        /^```$/ { path = ""; next }
        path { print > path }
    ' "$doc"
done
printf "coil --root src --root '${COIL_STDLIB:-../coil-stdlib/src}' %s\n" "$dir"/*.coil | scripts/run-checks.py
