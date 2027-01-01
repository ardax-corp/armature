#!/usr/bin/env bash
# Optional scalar instructions: encodings against LLVM, no such instruction
# in baseline objects, execution here and in QEMU, and the JIT load check.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/cpu-features.XXXXXXXX)
trap 'wait; rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -pthread -Iruntime)
sources=(tests/cpu_features.c runtime/linux_jit.c)

"$coil" package --release --fold-calls off --root src --root "$stdlib" \
    testing/cpu_features.coil -o "$work/emit" &
emitter=$!
for name in linux_jit linux_frames; do
    cc "${flags[@]}" -fPIC -c "runtime/$name.c" -o "$work/$name.o"
done
cc "${flags[@]}" -fPIC -c examples/jit_host.c -o "$work/jit_host.o"
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_host.a" "$work/jit_host.o"
# By default Coil compiles the test program itself for a CPU with BMI.
cpu=()
if [[ $(uname -m) == x86_64 ]]; then cpu=(--target-cpu x86-64-v2); fi
"$coil" package "${cpu[@]}" --root src --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_host \
    --link-static "armature_jit=$work/libarmature_jit.a" --link-static "jit_host=$work/libjit_host.a" \
    testing/cpu_features_jit.coil -o "$work/jit"
wait "$emitter"
LC_ALL=C python3 -B testing/cpu_features_check.py "$work"

declare -A tuned=(
    [x86_64]=x86_64+popcnt+lzcnt+bmi1+bmi2
    [aarch64]=aarch64+lse
    [riscv64]=riscv64+zba+zbb
)
host=$(uname -m)
for arch in x86_64 aarch64 riscv64; do
    "$work/emit" "$arch" functions base_ >"$work/$arch-base.o"
    "$work/emit" "${tuned[$arch]}" functions tuned_ >"$work/$arch-tuned.o"
    objects=("$work/$arch-base.o" "$work/$arch-tuned.o")
    extra=()
    if [[ $arch == aarch64 ]]; then
        "$work/emit" aarch64+lse atomics tuned_ >"$work/lse-helpers.o"
        objects+=("$work/lse-helpers.o")
        extra=(-DATOMICS)
    fi
    if [[ $arch == "$host" ]]; then
        cc "${flags[@]}" "${extra[@]}" "${sources[@]}" "${objects[@]}" -o "$work/$arch"
    else
        "$arch-linux-gnu-gcc" -static "${flags[@]}" "${extra[@]}" "${sources[@]}" "${objects[@]}" \
            -o "$work/$arch"
    fi
done

# The arguments are the feature bits the CPU must report and those to run.
run() {
    local status=0
    "$@" || status=$?
    # 77 means that this CPU lacks a feature, which the program checked.
    [[ $status == 0 || $status == 77 ]]
}
case $host in
x86_64) run "$work/x86_64" -1 60 ;;
aarch64) run "$work/aarch64" -1 64 ;;
riscv64) run "$work/riscv64" -1 3 ;;
esac
qemu-aarch64 -cpu max "$work/aarch64" 64 64
run qemu-aarch64 -cpu cortex-a53 "$work/aarch64" 0 64
qemu-riscv64 -cpu rv64,zba=true,zbb=true "$work/riscv64" 3 3
run qemu-riscv64 -cpu rv64,zba=true,zbb=false "$work/riscv64" 1 3
run qemu-riscv64 -cpu rv64,zba=false,zbb=true "$work/riscv64" 2 3
run qemu-riscv64 -cpu rv64,zba=false,zbb=false "$work/riscv64" 0 3
# Show that the execution check is not vacuous: the same program must die
# on a CPU without the instructions when nothing stops it first.
if (qemu-riscv64 -cpu rv64,zba=false,zbb=false "$work/riscv64" 0 0) 2>/dev/null; then
    echo "Zba and Zbb code ran on a CPU without them" >&2
    exit 1
fi
if [[ $host == x86_64 ]] && command -v qemu-x86_64 >/dev/null; then
    qemu-x86_64 -cpu max "$work/x86_64" 60 60
    run qemu-x86_64 -cpu Nehalem "$work/x86_64" 4 60
    run qemu-x86_64 -cpu qemu64 "$work/x86_64" 0 60
    for cpu in max max,-popcnt Nehalem; do
        qemu-x86_64 -cpu "$cpu" "$work/jit"
    done
fi
"$work/jit"
echo "Optional CPU features passed on $host and in QEMU"
