#!/usr/bin/env bash
# Execute the cross-compiled objects from check-sections.sh without target libc.
set -euo pipefail
cd "$(dirname "$0")/.."
for arch in aarch64 riscv64; do
    flags=()
    if [[ $arch == riscv64 ]]; then
        flags=(-march=rv64imfd -mabi=lp64d)
    fi
    for abi in index unwind owned-read temporary small writes nested text_rows reduce reduce-opt extrema extrema-opt; do
        source=tests/index.c
        opts=()
        if [[ $abi == unwind ]]; then
            opts=(-DUNWIND "target/$arch-elements.o")
        elif [[ $abi == temporary || $abi == small ]]; then
            source=tests/temporary.c
            if [[ $abi == small ]]; then opts=(-DSMALL); fi
        elif [[ $abi == text_rows ]]; then
            source=tests/nested.c
            opts=(-DTEXT_ROWS)
        elif [[ $abi == reduce* || $abi == extrema* ]]; then
            source="tests/${abi%-opt}.c"
        elif [[ $abi == writes || $abi == nested ]]; then
            source=tests/$abi.c
        elif [[ $abi == owned-read ]]; then
            source=tests/owned_read.c
            opts=("target/$arch-owned-write.o" "target/$arch-owned-arithmetic.o" "target/$arch-owned-power.o")
        fi
        clang "--target=$arch-linux-gnu" "${flags[@]}" "${opts[@]}" -fuse-ld=lld \
            -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
            -DCROSS_ENTRY -Wl,-e,_start "$source" "target/$arch-$abi.o" -o "target/$arch-$abi"
        "qemu-$arch" "target/$arch-$abi"
    done
    for mode in niche niche-opt forward forward-opt tag_fields tag_fields-opt child child-opt owned_child owned_child-opt owned_forward owned_forward-opt mapped mapped-opt dot dot-opt mixed_dot mixed_dot-opt mixed_stores mixed_stores-opt rounded rounded-opt counts counts-opt masks masks-opt lane_ops lane_ops-opt store_loops store_loops-opt store_ranges store_ranges-opt; do
        scripts/run-linux-fixture.sh "$arch" "target/$arch-$mode" "tests/${mode%-opt}.c" "target/$arch-$mode.o"
        if [[ $mode == store_ranges* ]]; then
            scripts/run-linux-fixture.sh "$arch" "target/$arch-independent-$mode" \
                tests/independent_stores.c "target/$arch-$mode.o"
        fi
    done
    for mode in pairs pairs-opt split; do
        objects=("target/$arch-$mode.o")
        if [[ $mode == split ]]; then
            objects=("target/$arch-pairs-consumers.o" "target/$arch-pairs-providers.o")
        fi
        clang "--target=$arch-linux-gnu" "${flags[@]}" -fuse-ld=lld \
            -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
            -DCROSS_ENTRY -Wl,-e,_start tests/pairs.c "${objects[@]}" -o "target/$arch-check-pairs"
        "qemu-$arch" "target/$arch-check-pairs"
    done
    for mode in group split; do
        objects=("target/$arch-group.o" "target/$arch-dispatch.o" "target/$arch-factory.o" "target/$arch-retained.o")
        if [[ $mode == split ]]; then
            objects=("target/$arch-caller.o" "target/$arch-provider.o"
                     "target/$arch-dispatch-consumer.o" "target/$arch-dispatch-provider.o"
                     "target/$arch-factory-consumer.o" "target/$arch-factory-provider.o"
                     -DCOIL_RC "target/$arch-runtime.o" "target/$arch-owned.o" "target/$arch-samples.o")
        fi
        clang "--target=$arch-linux-gnu" "${flags[@]}" -fuse-ld=lld \
            -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
            -DCROSS_ENTRY -Wl,-e,_start tests/section_calls.c tests/dispatch.c tests/choices.c tests/captures.c tests/two_captures.c \
            tests/factory.c tests/retained.c \
            tests/iteration.c tests/carried.c "target/$arch-carried.o" "target/$arch-iteration.o" "target/$arch-two.o" "target/$arch-captures.o" "target/$arch-branch_sum.o" \
            "${objects[@]}" "target/$arch-choices-$mode.o" "target/$arch-numeric.o" "target/$arch-clocks.o" "target/$arch-raw.o" -o "target/$arch-section-calls"
        "qemu-$arch" "target/$arch-section-calls"
    done
    echo "$arch binary MIR recursive, mixed scalar, host and numeric calls passed"
done
# The C caller stays on the base ISA. Only Armature's view loop uses V.
for mode in reduce reduce-opt; do
    clang --target=riscv64-linux-gnu -march=rv64imfd -mabi=lp64d -fuse-ld=lld \
        -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
        -DCROSS_ENTRY -Wl,-e,_start tests/reduce.c "target/rvv-$mode.o" -o "target/rvv-$mode"
    for bits in 128 256 512; do
        qemu-riscv64 -cpu "rv64,v=true,vlen=$bits,vext_spec=v1.0" "target/rvv-$mode"
    done
    echo "RVV $mode passed at VLEN 128, 256 and 512"
done
