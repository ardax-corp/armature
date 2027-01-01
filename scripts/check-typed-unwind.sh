#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_host.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/host"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64 riscv64+v); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("${arch%+v}-linux-gnu-g++" -static)
        run=("qemu-${arch%+v}")
        if [[ $arch == riscv64+v ]]; then
            # The statically linked guest libc can require RVA23, including Zcb and Zicond.
            run+=(-cpu max,vlen=128)
        fi
    fi
    for mode in throwing conditional pair_cleanup managed_pairs; do
        source="tests/typed_$mode.cpp"
        if [[ $mode == pair_cleanup ]]; then source=tests/pair_cleanup.cpp; fi
        modes=(2 3)
        if [[ $mode == managed_pairs ]]; then modes=(0 1 2 3); fi
        for flags in "${modes[@]}"; do
            options=()
            if ((flags < 2)); then options+=(-DNO_CLEANUP); fi
            "$work/host" "$arch" "$flags" "$mode" >"$work/function.o"
            if [[ $arch == riscv64+v ]]; then
                readelf -A "$work/function.o" | grep -F '_v1p0_' >/dev/null
            fi
            "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
                -fomit-frame-pointer -Wl,-z,text -DPAIR_TYPED "${options[@]}" "$source" "$work/function.o" -o "$work/run"
            "${run[@]}" "$work/run"
        done
        echo "$arch typed $mode passed (plain and optimized)"
    done
done
