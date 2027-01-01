#!/usr/bin/env bash
# Run everything, or only the named parts:
#   format        source formatting
#   guide         every example of the guide
#   units         tests/*.coil
#   objects       objects from examples/, linked with C and run
# guide:I/N and units:I/N run the I-th of N shares.
# --cross also runs the objects of the other architectures.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
cross=0
parts=()
for arg in "$@"; do
    case $arg in
        --cross) cross=1 ;;
        format|guide|units|objects|guide:[1-9]/[1-9]|units:[1-9]/[1-9])
            share=${arg#*:}
            if [[ $arg == *:* ]] && (( ${share%/*} > ${share#*/} )); then
                echo "no such share: $arg" >&2
                exit 2
            fi
            parts+=("$arg") ;;
        *) echo "unknown part $arg" >&2; exit 2 ;;
    esac
done
if (( ${#parts[@]} == 0 )); then parts=(format guide units objects); fi
mkdir -p target

units() {
    local files share=${1%/*} shares=${1#*/}
    mapfile -t files < <(find tests -name '*.coil' | LC_ALL=C sort | awk -v i="$share" -v n="$shares" 'NR % n == i % n')
    coil test --root testing --root interface --root src --root "$stdlib" "${files[@]}"
}

# Read lines with an output file, a program and its arguments.
emit() {
    STDLIB=$stdlib xargs -P "$(nproc)" -L 1 bash -c \
        'coil --fold-calls off --root src --root "$STDLIB" "$1" -- "${@:2}" > "$0" || { echo "$1 ${*:2} failed" >&2; exit 1; }'
}

objects() {
    coil --fold-calls off --root src --root "$stdlib" testing/layout_check.coil > target/layout-check.c
    test "$(grep -c '^_Static_assert' target/layout-check.c)" -eq 3072
    coil --fold-calls off --root src --root "$stdlib" examples/custom-elf.coil > target/custom-elf.o
    header=$(LC_ALL=C readelf -h target/custom-elf.o)
    grep -E 'Machine: +RISC-V' <<< "$header"
    grep -E 'Flags: +0x4, double-float ABI' <<< "$header"
    # One driver emits the same data/relocation fixture for every object format.
    coil package --release --fold-calls off --root src --root "$stdlib" examples/data.coil -o target/emit-data
    for arch in x86_64 aarch64 riscv64 x86_64-macos aarch64-macos x86_64-windows; do
        target/emit-data "$arch" > "target/$arch-data.o"
    done
    for arch in x86_64 aarch64 riscv64; do
        if [[ $arch != riscv64 ]]; then
            echo "target/$arch.o examples/emit.coil $arch"
            echo "target/$arch-flow.o examples/emit.coil $arch flow"
        fi
        for example in typed blocks memory narrow callback module void traps floating records limbs vector; do
            echo "target/$arch-$example.o examples/$example.coil $arch"
        done
        echo "target/$arch-sites.o testing/trap_sites.coil $arch"
        for case in reduction loop wide; do
            echo "target/$arch-$case.o examples/pressure.coil $arch $case"
        done
    done | emit
    for arch in x86_64 aarch64; do
        readelf -Ws "target/$arch.o" | grep 'FUNC .*GLOBAL .* example$'
    done
    host=$(uname -m)
    if [[ $host == x86_64 || $host == aarch64 || $host == riscv64 ]]; then
        cc -std=c11 -O2 -Wall -Wextra -Werror -DNATIVE_TEST tests/vector_value.c "target/$host-vector.o" -o target/vector-native
        target/vector-native
    fi
    cc -std=c11 -O2 -Wall -Wextra -Werror tests/native.c tests/module.c \
        "target/$host"{,-flow,-typed,-blocks,-reduction,-loop,-wide,-memory,-narrow,-callback,-module}.o -o target/native
    target/native
    cc -std=c11 -O2 -Wall -Wextra -Werror -DNATIVE_TEST tests/void.c "target/$host-void.o" -o target/void-native
    target/void-native
    cc -std=c11 -O2 -Wall -Wextra -Werror -DNATIVE_TEST tests/data.c "target/$host-data.o" -o target/data-native
    target/data-native
    cc -fPIC -shared -Wl,-z,defs,-z,text -O2 tests/data.c "target/$host-data.o" -o target/data-shared.so
    python3 -c 'import ctypes; assert ctypes.CDLL("./target/data-shared.so").run_data() == 0'
    cc -std=c11 -O2 -Wall -Wextra -Werror -DNATIVE_TEST tests/floating.c "target/$host-floating.o" -o target/float-native
    target/float-native
    cc -std=c11 -O2 -Wall -Wextra -Werror -DNATIVE_TEST tests/records.c "target/$host-records.o" -o target/records-native
    target/records-native
    if (( cross )); then
        coil --fold-calls off --root src --root "$stdlib" testing/rv64_stress.coil > target/rv64-stress.bin
        python3 tests/cross.py target
        python3 tests/callback.py target
    fi
}

for part in "${parts[@]}"; do
    case $part in
        format) coil fmt --check src tests testing examples benchmarks interface ;;
        guide) scripts/check-docs.sh ;;
        guide:*) scripts/check-docs.sh "${part#guide:}" ;;
        units) units 1/1 ;;
        units:*) units "${part#units:}" ;;
        objects) objects ;;
    esac
done
