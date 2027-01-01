#!/usr/bin/env bash
# Compile one supported Coil function to a relocatable object.
set -euo pipefail
if [[ $# -lt 4 || $# -gt 8 ]]; then
    echo "usage: $0 SOURCE FUNCTION {x86_64|aarch64|riscv64|riscv64+v|x86_64-macos|aarch64-macos|x86_64-windows} OUTPUT.o [HANDLER] [--optimize] [--unwind-tables] [--libm]" >&2
    exit 2
fi
root=$(cd "$(dirname "$0")/.." && pwd)
export PATH="$root/.tools:$PATH"
stdlib=${COIL_STDLIB:-$root/../coil-stdlib/src}
source_file=$1
name=$2
arch=$3
output=$4
if [[ -d $output || ! $name =~ ^[a-zA-Z_][a-zA-Z_0-9]*$ || $output != *.o || $source_file -ef $output ]]; then
    echo "expected a plain function name and a separate .o output path" >&2
    exit 2
fi
tmp=$(mktemp -d)
trap 'rm -f "$tmp/body.mir" "$tmp/body.o"; rmdir "$tmp"' EXIT
coil dissect --fold-calls off --root "$stdlib" --fn "$name" "$source_file" > "$tmp/body.mir"
coil --allow-read --root "$root/src" --root "$root/interface" --root "$root/adapters" --root "$stdlib" \
    "$root/adapters/import.coil" -- "$arch" "$name" "$tmp/body.mir" "${@:5}" > "$tmp/body.o"
mv -T -- "$tmp/body.o" "$output"
