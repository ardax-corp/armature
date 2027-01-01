// One owner stays live through two potentially throwing variadic calls.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    assert(argc == 3);
    int64_t group[] = {
        0x41524d54, 1, 31,
        ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES |
            ARM_FEATURE_VARIADIC | ARM_FEATURE_CLEANUP,
        0, 1, 2, 2,
        ARM_I64, 5, ARM_OWNER, ARM_I64, ARM_I32, ARM_F64, ARM_I64,
        ARM_I64, 1, ARM_I32,
        ARM_VOID, 1, ARM_OWNER,
        1, 3,
        ARM_VARIADIC, -1, 1, 3, 2, 3, 4,
        ARM_VARIADIC, 1, 1, 3, 2, 3, 5,
        ARM_CALL, 2, 1, 0,
        ARM_RETURN, 6,
    };
    assert(group[23] == ARM_VARIADIC && group[30] == ARM_VARIADIC);
    const char *locations =
        "0\t23\t11\t1\tvararg_unwind.coil\n"
        "0\t30\t41\t1\tvararg_unwind.coil\n"
        "0\t37\t31\t1\tvararg_unwind.coil\n";
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_handle h = armature_compile_typed_debug_v1(
        argv[1], "run_both,first_call,drop_ref", group,
        sizeof(group) / sizeof(group[0]), atoi(argv[2]), locations);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s: %s\n", argv[1], armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h) && !coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
}
