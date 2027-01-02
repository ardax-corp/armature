#!/usr/bin/env bash
# Native C++ exception handling through live Armature JIT images, on
# Linux and macOS. --cross adds Linux guests.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
runtime=(linux_jit linux_frames)
libraries=(--link-arg=-lstdc++ --link-arg=-lgcc_s)
if [[ $(uname -s) == Darwin ]]; then
    runtime=(macos_jit)
    libraries=(--link-arg=-lc++)
fi
objects=()
for source in "${runtime[@]}"; do
    cc -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
    objects+=("$work/$source.o")
done
c++ -std=c++17 "${flags[@]}" -c examples/jit_cleanup_host.cpp -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "${objects[@]}"
ar rcs "$work/libjit_cleanup_host.a" "$work/host.o"
"${COIL:-coil}" package --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_cleanup_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_cleanup_host=$work/libjit_cleanup_host.a" \
    "${libraries[@]}" examples/jit_cleanup.coil -o "$work/jit-cleanup"
"$work/jit-cleanup"

# Cross-compile the same graph on the host. Replace only import markers
# before publishing the guest mapping and registering its frame table.
if [[ ${1:-} != --cross ]]; then exit 0; fi
"${COIL:-coil}" package --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off testing/jit_cleanup_image.coil -o "$work/emit"
scripts/run-typed-guest.sh "$work" graph
