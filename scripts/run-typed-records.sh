#!/usr/bin/env bash
# Run on a native runner with the objects exported by check-typed.sh.
# CC and CXX select other compilers and RUNNER a program that starts the results.
set -euo pipefail
arch=$1
fixtures=$2
cc=(${CC:-clang})
cxx=(${CXX:-clang++})
run() {
    if [[ -n ${RUNNER:-} ]]; then "$RUNNER" "$1"; else "$1"; fi
}
groups=(args varargs managed_varargs pairs compact memory moves switch slots vectors wide widths handles fallible acquire cleanup managed_stack)
if [[ $arch != x86_64-windows ]]; then groups+=(wideabi); fi
if [[ ${3:-} == --direct ]]; then groups+=(direct); fi
for flags in 0 3; do
    output="$fixtures/$arch-status-$flags.exe"
    "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror tests/typed_status_run.c \
        "$fixtures/$arch-status-$flags.o" -o "$output"
    run "$output"
    output="$fixtures/$arch-projection-$flags.exe"
    "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror -DARM_PROJECTION_RUN tests/typed_projection.c \
        "$fixtures/$arch-projection-$flags.o" -o "$output"
    run "$output"
    for group in "${groups[@]}"; do
        output="$fixtures/$arch-$group-$flags.exe"
        "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror "tests/typed_${group%s}_run.c" \
            "$fixtures/$arch-$group-$flags.o" -o "$output"
        run "$output"
    done
    output="$fixtures/$arch-managed_pairs-$flags.exe"
    pair_object="$fixtures/$arch-managed_pairs-$flags.o"
    if [[ $arch == x86_64-windows && -z ${CXX:-} ]]; then
        # Use a VS developer shell so the compiler and STL versions match.
        # Hyphen options avoid Git Bash converting switches to paths.
        cl.exe -nologo -std:c++17 -EHsc -O2 -DNO_CLEANUP tests/typed_managed_pairs.cpp \
            "-Fo$fixtures/managed-host-$flags.obj" "-Fe$output" -link "$pair_object"
    else
        "${cxx[@]}" -std=c++17 -O2 -DNO_CLEANUP tests/typed_managed_pairs.cpp "$pair_object" -o "$output"
    fi
    run "$output"
    if [[ ${3:-} == --direct ]]; then
        output="$fixtures/$arch-direct_atomics-$flags.exe"
        "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror tests/typed_direct_atomics.c \
            "$fixtures/$arch-direct_atomics-$flags.o" "$fixtures/$arch-atomic_helpers.o" -o "$output"
        run "$output"
        for group in direct_num direct_try_row direct_try_replace direct_try_keep; do
            output="$fixtures/$arch-$group-$flags.exe"
            "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror "tests/$group.c" \
                "$fixtures/$arch-$group-$flags.o" -o "$output"
            run "$output"
        done
        for group in direct_pairs direct_select direct_memory direct_switch direct_callbacks \
                     direct_choices direct_captures direct_two direct_iteration direct_carried direct_factory \
                     direct_factory_choices direct_rolling direct_rolling_sizes; do
            src="tests/typed_$group.c"
            if [[ $group == direct_pairs ]]; then src=tests/pairs.c; fi
            if [[ $group == direct_select ]]; then src=tests/typed_direct_pairs.c; fi
            output="$fixtures/$arch-$group-$flags.exe"
            "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group-$flags.o" -o "$output"
            run "$output"
        done
    fi
done
if [[ $arch == *-macos ]]; then
    # Owners released by landing pads while a C++ exception passes.
    for group in throwing conditional pair_cleanup managed_pairs; do
        src="tests/typed_$group.cpp"
        if [[ $group == pair_cleanup ]]; then src=tests/pair_cleanup.cpp; fi
        for flags in 2 3; do
            output="$fixtures/$arch-unwind_$group-$flags.exe"
            "${cxx[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fomit-frame-pointer -DPAIR_TYPED "$src" \
                "$fixtures/$arch-unwind_$group-$flags.o" -o "$output"
            run "$output"
        done
    done
fi
if [[ ${3:-} == --direct ]]; then
    for name in extern_bool extern_integers extern_void extern_ptr direct_handles direct_arrays direct_reads direct_writes direct_elements direct_owned direct_borrow_joins direct_replace direct_keep direct_returned direct_live direct_live_checked direct_live_multi direct_live_branch direct_live_nested; do
        output="$fixtures/$arch-$name.exe"
        "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror "tests/$name.c" "$fixtures/$arch-$name.o" -o "$output"
        run "$output"
    done
fi
