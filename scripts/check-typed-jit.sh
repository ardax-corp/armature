#!/usr/bin/env bash
# Exercise the in-memory typed handoff, unwind registration and debug rows together.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/typed-jit.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
flags=(-O2 -Wall -Wextra -Werror -fPIC -pthread -fomit-frame-pointer -fasynchronous-unwind-tables)
for source in linux_jit linux_frames linux_debug; do
    cc -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
done
c++ -std=c++17 "${flags[@]}" -Iinterface -c tests/typed_jit_host.cpp -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o" "$work/linux_debug.o"
ar rcs "$work/libtyped_jit_host.a" "$work/host.o"
"${COIL:-coil}" package --root testing --root src --root interface --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off --allow-memory --allow-dload armature_jit --allow-dload typed_jit_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "typed_jit_host=$work/libtyped_jit_host.a" \
    --link-arg=-lstdc++ --link-arg=-lgcc_s testing/typed_jit.coil -o "$work/typed-jit"
"$work/typed-jit"
if [[ ${1:-} == --cross ]]; then
    scripts/run-typed-guest.sh "$work"
fi
