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
    [x86_64-windows]=x86_64-windows+popcnt+lzcnt+bmi1+bmi2
    [x86_64-macos]=x86_64-macos+popcnt+lzcnt+bmi1+bmi2
    [aarch64-macos]=aarch64-macos+lse
)
# Objects for the native jobs and Wine, see scripts/run-graph-fixtures.sh.
if [[ -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
    mkdir -p "$ARMATURE_GRAPH_FIXTURES"
    for arch in x86_64-windows x86_64-macos aarch64-macos; do
        fixture=$ARMATURE_GRAPH_FIXTURES/$arch-cpu
        "$work/emit" "$arch" functions base_ >"$fixture-base.o"
        "$work/emit" "${tuned[$arch]}" functions tuned_ >"$fixture-tuned.o"
        if [[ $arch == aarch64-macos ]]; then
            "$work/emit" "${tuned[$arch]}" atomics tuned_ >"$fixture-atomics.o"
        fi
    done
fi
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
    elif [[ $arch == aarch64 ]]; then
        "$arch-linux-gnu-gcc" -static "${flags[@]}" "${extra[@]}" "${sources[@]}" "${objects[@]}" \
            -o "$work/$arch"
    fi
done

# A distribution can build its C library for x86-64-v3 or RVA23. Emulate the
# smaller CPUs without one. Only the feature query of the runtime is linked.
for arch in x86_64 riscv64; do
    isa=()
    if [[ $arch == riscv64 ]]; then isa=(-march=rv64imfd -mabi=lp64d); fi
    clang --target="$arch-linux-gnu" "${isa[@]}" -fuse-ld=lld -ffreestanding -fno-stack-protector \
        -ffunction-sections -Wl,--gc-sections -nostdlib -static -Wl,-e,_start "${flags[@]}" \
        tests/linux_start.S tests/linux_syscall.S "${sources[@]}" \
        "$work/$arch-base.o" "$work/$arch-tuned.o" -o "$work/$arch-bare"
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
# The framed macOS bodies take scalars where Linux does, so run them here too.
for arch in x86_64 aarch64; do
    target=$arch-macos
    "$work/emit" "$target" carried base_ >"$work/$target-base.o"
    "$work/emit" "${tuned[$target]}" carried tuned_ >"$work/$target-tuned.o"
    cc=$arch-linux-gnu-gcc
    if [[ $arch == "$host" ]]; then cc=cc; fi
    "$cc" -static "${flags[@]}" "${sources[@]}" "$work/$target-base.o" "$work/$target-tuned.o" \
        -o "$work/$target"
done
if [[ $host == x86_64 ]]; then run "$work/x86_64-macos" -1 60; fi
qemu-aarch64 -cpu max "$work/aarch64-macos" 64 64
qemu-riscv64 -cpu rv64,zba=true,zbb=true "$work/riscv64-bare" 3 3
run qemu-riscv64 -cpu rv64,zba=true,zbb=false "$work/riscv64-bare" 1 3
run qemu-riscv64 -cpu rv64,zba=false,zbb=true "$work/riscv64-bare" 2 3
run qemu-riscv64 -cpu rv64,zba=false,zbb=false "$work/riscv64-bare" 0 3
# Show that the execution check is not vacuous: the same program must die
# on a CPU without the instructions when nothing stops it first.
status=0
(qemu-riscv64 -cpu rv64,zba=false,zbb=false "$work/riscv64-bare" 0 0) 2>/dev/null || status=$?
if [[ $status != 132 ]]; then # SIGILL
    echo "Zba and Zbb code did not trap on a CPU without them" >&2
    exit 1
fi
if [[ $host == x86_64 ]] && command -v qemu-x86_64 >/dev/null; then
    qemu-x86_64 -cpu max "$work/x86_64-bare" 60 60
    run qemu-x86_64 -cpu Nehalem "$work/x86_64-bare" 4 60
    run qemu-x86_64 -cpu qemu64 "$work/x86_64-bare" 0 60
    for cpu in max max,-popcnt Nehalem; do
        # This program needs a C library, which may not start on a smaller CPU.
        if qemu-x86_64 -cpu "$cpu" /bin/true 2>/dev/null; then
            qemu-x86_64 -cpu "$cpu" "$work/jit"
        else
            echo "skipped the JIT load check on $cpu, the C library needs more"
        fi
    done
fi
"$work/jit"
echo "Optional CPU features passed on $host and in QEMU"
