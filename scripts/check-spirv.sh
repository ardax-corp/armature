#!/usr/bin/env bash
# Validate compute shaders and compare them with native code from the same
# graphs. Needs spirv-tools, libvulkan-dev and mesa-vulkan-drivers, no GPU.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/spirv.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --allow-read --allow-write --root testing --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/spirv_cases.coil -o "$work/emit"
mkdir "$work/shaders"
"$work/emit" "$work/shaders" >"$work/names"
find "$work/shaders" -name '*.spv' -print0 |
    xargs -0 -P "$(nproc)" -n 1 spirv-val --target-env vulkan1.2
echo "$(find "$work/shaders" -name '*.spv' | wc -l) modules are valid"
cc -shared -O2 -fPIC -fvisibility=hidden "$work/shaders/reference.o" tests/spirv_native.c -o "$work/shaders/reference.so"
cc -std=c11 -O2 -Wall -Wextra -Werror tests/spirv_run.c -lvulkan -ldl -o "$work/run"
jobs=()
parts=$(nproc)
for ((i = 0; i < parts; i++)); do
    "$work/run" "$work/shaders" "$i" "$parts" <"$work/names" &
    jobs+=($!)
done
failed=0
for job in "${jobs[@]}"; do wait "$job" || failed=1; done
exit "$failed"
