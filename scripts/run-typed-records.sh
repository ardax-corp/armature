#!/usr/bin/env bash
# Run on a native runner with the objects exported by check-typed.sh.
set -euo pipefail
arch=$1
fixtures=$2
groups=(args pairs compact memory moves switch slots vectors wide widths handles fallible acquire cleanup)
if [[ $arch != x86_64-windows ]]; then groups+=(wideabi); fi
if [[ ${3:-} == --direct ]]; then groups+=(direct); fi
for flags in 0 3; do
    for group in "${groups[@]}"; do
        output="$fixtures/$arch-$group-$flags.exe"
        clang -std=c11 -O2 -Wall -Wextra -Werror "tests/typed_${group%s}_run.c" \
            "$fixtures/$arch-$group-$flags.o" -o "$output"
        "$output"
    done
    if [[ ${3:-} == --direct ]]; then
        output="$fixtures/$arch-direct_atomics-$flags.exe"
        clang -std=c11 -O2 -Wall -Wextra -Werror tests/typed_direct_atomics.c \
            "$fixtures/$arch-direct_atomics-$flags.o" "$fixtures/$arch-atomic_helpers.o" -o "$output"
        "$output"
        for group in direct_pairs direct_select direct_memory direct_switch direct_callbacks direct_choices; do
            src=tests/pairs.c
            if [[ $group == direct_select ]]; then src=tests/typed_direct_pairs.c; fi
            if [[ $group == direct_memory ]]; then src=tests/typed_direct_memory.c; fi
            if [[ $group == direct_switch ]]; then src=tests/typed_direct_switch.c; fi
            if [[ $group == direct_callbacks ]]; then src=tests/typed_direct_callbacks.c; fi
            if [[ $group == direct_choices ]]; then src=tests/typed_direct_choices.c; fi
            output="$fixtures/$arch-$group-$flags.exe"
            clang -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group-$flags.o" -o "$output"
            "$output"
        done
    fi
done
if [[ ${3:-} == --direct ]]; then
    for name in extern_bool extern_integers extern_void extern_ptr direct_handles direct_arrays direct_reads direct_writes direct_elements direct_owned direct_replace direct_keep direct_returned; do
        output="$fixtures/$arch-$name.exe"
        clang -std=c11 -O2 -Wall -Wextra -Werror "tests/$name.c" "$fixtures/$arch-$name.o" -o "$output"
        "$output"
    done
fi
