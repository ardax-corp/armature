#!/usr/bin/env bash
# Read trusted compiler output. Never execute the input archive.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
selector=$root/target/archive-build/debug/armature-select
emitter=$root/target/armature-emit
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ $# == 2 && $2 == --list ]]; then
    exec "$selector" "$1" --list
fi
if [[ $# -lt 4 || $2 == --list || $4 != *.o || -d $4 || $1 -ef $4 ]]; then
    echo "usage: $0 ARCHIVE.ccoil NAMES ARCH OUTPUT.o [HANDLER] [OPTIONS...] or ARCHIVE.ccoil --list" >&2
    exit 2
fi
archive=$1
names=$2
arch=$3
output=$4
shift 4
# Stage next to the destination to publish with a single rename.
tmp=$(mktemp -d -- "$(dirname -- "$output")/.armature.XXXXXXXX")
trap 'rm -f -- "$tmp/bodies.cnmir" "$tmp/module.o"; rmdir -- "$tmp"' EXIT
"$selector" "$archive" "$names" > "$tmp/bodies.cnmir"
"$emitter" "$arch" "$names" "$tmp/bodies.cnmir" "$@" > "$tmp/module.o"
mv -T -- "$tmp/module.o" "$output"
