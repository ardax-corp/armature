#!/usr/bin/env bash
# Compare direct emission with ordered assembly from two concurrent compilers.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/compiled.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/compiled.coil -o "$work/emit"
cat >"$work/main.c" <<'C'
extern long long sum_square(long long);
int main(void) {
    return sum_square(6) != 42 || sum_square(-4) != 12;
}
C
for target in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    "$work/emit" "$target" --serial >"$work/direct.o"
    "$work/emit" "$target" >"$work/worker.o"
    cmp "$work/direct.o" "$work/worker.o"
    "$work/emit" "$target" --batch >"$work/batch.o"
    cmp "$work/direct.o" "$work/batch.o"
    case $target in
        x86_64)
            cc -O2 "$work/main.c" "$work/worker.o" -o "$work/run"
            "$work/run" ;;
        aarch64|riscv64)
            if [[ ${1:-} == --cross ]]; then
                "$target-linux-gnu-gcc" -O2 -static "$work/main.c" "$work/worker.o" -o "$work/run"
                "qemu-$target" "$work/run"
            fi ;;
    esac
    echo "$target compiled object matches direct emission"
done
