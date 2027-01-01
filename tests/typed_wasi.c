// Exercise Coil runtime import names without explicit memory operations.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int64_t group[] = {
    ARM_FFI_HEADER(1, 1),
    ARM_VOID, 0,
    ARM_I32, 2, ARM_I32, ARM_I32,
    1, 3, ARM_CONST, ARM_I32, 64, ARM_CONST, ARM_I32, 68,
    ARM_CALL, 1, 2, 0, 1, ARM_RETURN_VOID,
};

int main(int argc, char **argv) {
    assert(argc == 3);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = atoi(argv[2]);
    int64_t n = sizeof(group) / sizeof(*group);
    coil_handle bad = armature_compile_typed_v1("wasm32-wasip1", "_start,coil_wasi_fd_write",
                                                group, n, flags);
    assert(bad && !armature_size_v1(bad) && *armature_error_v1(bad));
    assert(coil_handle_release(bad));
    coil_handle h = armature_compile_typed_v1(argv[1], "_start,coil_wasi_args_sizes_get",
                                              group, n, flags);
    assert(h);
    int64_t size = armature_size_v1(h);
    if (size <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(size);
    assert(bytes && armature_copy_v1(h, bytes, size) == size);
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, size, stdout) == (size_t)size);
    free(bytes);
    return 0;
}
