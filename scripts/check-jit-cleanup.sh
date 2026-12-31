#!/usr/bin/env bash
# Native Linux C++ exception handling through live Armature JIT images.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
for source in linux_jit linux_frames; do
    cc -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
done
c++ -std=c++17 "${flags[@]}" -c examples/jit_cleanup_host.cpp -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_cleanup_host.a" "$work/host.o"
"${COIL:-coil}" package --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_cleanup_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_cleanup_host=$work/libjit_cleanup_host.a" \
    --link-arg=-lstdc++ --link-arg=-lgcc_s examples/jit_cleanup.coil -o "$work/jit-cleanup"
"$work/jit-cleanup"

# Cross-compile the same graph on the host. Replace only import markers
# before publishing the guest mapping and registering its frame table.
if [[ ${1:-} != --cross ]]; then exit 0; fi
"${COIL:-coil}" package --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off testing/jit_cleanup_image.coil -o "$work/emit"
scripts/run-typed-guest.sh "$work" graph
