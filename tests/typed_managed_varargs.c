// Only the scalar obtained by borrowing the handle enters the variadic tail.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define WRAPPER ARM_I64, 4, ARM_OWNER, ARM_I64, ARM_I32, ARM_F64
#define PROBE(pointer) 1, 5, ARM_CALL, 2, 1, 0, \
    ARM_VARIADIC, pointer, 3, 3, 2, 4, 3, \
    ARM_CALL, 2, 1, 0, ARM_CALL, 4, 1, 0, \
    ARM_XOR, 5, 6, ARM_RETURN, 8

static int64_t group[] = {
    ARM_MANAGED_VARIADIC_HEADER(2, 3),
    WRAPPER, WRAPPER,
    ARM_I64, 1, ARM_BORROW,
    ARM_I64, 1, ARM_I32,
    ARM_VOID, 1, ARM_OWNER,
    PROBE(-1), PROBE(1),
};
static const char names[] = "managed_direct,managed_indirect,read_value,inspect_value,release_value";
static const char locations[] =
    "0\t30\t11\t1\tmanaged_varargs.coil\n"
    "0\t34\t21\t1\tmanaged_varargs.coil\n"
    "0\t45\t31\t1\tmanaged_varargs.coil\n"
    "1\t60\t41\t1\tmanaged_varargs.coil\n";

int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    assert(group[30] == ARM_CALL && group[34] == ARM_VARIADIC && group[45] == ARM_CALL);
    assert(group[60] == ARM_VARIADIC && group[61] == 1);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int64_t flags = atoi(argv[2]);
    if (argc == 4) flags |= ARM_TYPED_JOBS(atoi(argv[3]));
    int64_t count = sizeof(group) / sizeof(group[0]);
    coil_handle h = flags
        ? armature_compile_typed_debug_v1(argv[1], names, group, count, flags, locations)
        : armature_compile_typed_v1(argv[1], names, group, count, flags);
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
    return 0;
}
