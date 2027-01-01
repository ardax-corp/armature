#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
coil fmt --check src tests testing examples benchmarks interface
scripts/check-docs.sh
coil test --root testing --root interface --root src --root "$stdlib" tests
mkdir -p target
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
        coil --fold-calls off --root src --root "$stdlib" examples/emit.coil -- "$arch" > "target/$arch.o"
        coil --fold-calls off --root src --root "$stdlib" examples/emit.coil -- "$arch" flow > "target/$arch-flow.o"
        readelf -Ws "target/$arch.o" | grep 'FUNC .*GLOBAL .* example$'
    fi
    for example in typed blocks memory narrow callback module void traps floating records limbs vector; do
        coil --fold-calls off --root src --root "$stdlib" "examples/$example.coil" -- "$arch" > "target/$arch-$example.o"
    done
    coil --fold-calls off --root src --root "$stdlib" testing/trap_sites.coil -- "$arch" > "target/$arch-sites.o"
    for case in reduction loop wide; do
        coil --fold-calls off --root src --root "$stdlib" examples/pressure.coil -- "$arch" "$case" > "target/$arch-$case.o"
    done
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
if [[ ${1:-} == --cross ]]; then
    coil --fold-calls off --root src --root "$stdlib" testing/rv64_stress.coil > target/rv64-stress.bin
    python3 tests/cross.py target
    python3 tests/callback.py target
fi
