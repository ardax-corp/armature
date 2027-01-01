#!/usr/bin/env bash
# Shared by the graph and typed cleanup fixtures. The host executable
# emits a plan and the guest supplies real addresses before publication.
set -euo pipefail
work=$1
mode=${2:-typed}
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
case $mode in
    typed)
        emit="$work/typed-jit"
        variants=(direct indirect)
        options=(--image)
        defines=(-DTYPED_JIT)
        source_file=tests/typed_jit_host.cpp
        ;;
    graph)
        emit="$work/emit"
        variants=(direct)
        options=()
        defines=()
        source_file=examples/jit_cleanup_host.cpp
        ;;
    *) exit 2 ;;
esac
targets=(x86_64 aarch64 riscv64)
if [[ $mode == typed ]]; then targets+=(riscv64+v); fi
for arch in "${targets[@]}"; do
    profile=base
    cc=cc
    compiler=(g++)
    run=()
    if [[ $arch != x86_64 ]]; then
        cc="${arch%+v}-linux-gnu-gcc"
        compiler=("${arch%+v}-linux-gnu-g++" -static)
        run=("qemu-${arch%+v}")
        if [[ $arch == riscv64+v ]]; then
            profile=rvv
            # The statically linked guest libc can require RVA23, including Zcb and Zicond.
            run+=(-cpu max,vlen=128)
        fi
    fi
    images=()
    echo 'static constexpr Layout layouts[] = {' >"$work/cleanup_layout.h"
    for variant in "${variants[@]}"; do
        extra=()
        if [[ $variant == indirect ]]; then extra=(--indirect); fi
        images+=("$work/$variant.image")
        "$emit" "$arch" "${options[@]}" "${extra[@]}" >"$work/$variant.image"
        layout=$("$emit" "$arch" --layout "${extra[@]}")
        if [[ $mode == typed ]]; then
            [[ ${layout##* } == "$profile" ]] || { echo "wrong guest ISA for $arch" >&2; exit 1; }
            layout=${layout% *}
        fi
        printf '    {%s},\n' "${layout// /,}" >>"$work/cleanup_layout.h"
    done
    echo '};' >>"$work/cleanup_layout.h"
    for source in linux_jit linux_frames; do
        "$cc" -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
    done
    "${compiler[@]}" -std=c++17 "${flags[@]}" -I"$work" -Iruntime -Iinterface "${defines[@]}" tests/jit_cleanup_image.cpp \
        "$source_file" "$work/linux_jit.o" "$work/linux_frames.o" -o "$work/throw"
    "${run[@]}" "$work/throw" "${images[@]}"
    echo "$arch Linux $mode JIT cleanup and resume passed (${variants[*]})"
done
