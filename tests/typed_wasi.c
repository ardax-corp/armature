// Exercise Coil runtime import names without explicit memory operations.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int64_t group[] = {
    ARM_FFI_HEADER(1, 1),
    ARM_VOID, 0,
    ARM_I32, 2, ARM_I32, ARM_I32,
    1, 3, ARM_CONST, ARM_I32, 64, ARM_CONST, ARM_I32, 68,
    ARM_CALL, 1, 2, 0, 1, ARM_RETURN_VOID,
};

int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = atoi(argv[2]);
    int64_t n = sizeof(group) / sizeof(*group);
    int adapted = argc == 4;
    int prelude_mode = adapted && strcmp(argv[3], "physical");
    const char *invalid = adapted ? "_start,coil_wasi_fd_write" : "_start,wasi_snapshot_preview1.fd_write";
    const char *names = adapted ? "_start,coil_wasi_args_sizes_get" : "_start,wasi_snapshot_preview1.args_sizes_get";
    coil_handle bad = armature_compile_typed_v1("wasm32-wasip1", invalid,
                                                group, n, flags);
    assert(bad && !armature_size_v1(bad) && *armature_error_v1(bad));
    assert(coil_handle_release(bad));
    // Match the all-int declarations in Coil's runtime. The adapter must
    // preserve clock precision, wrap offsets and sign extend errno.
    int64_t prelude[] = {
        ARM_FFI_HEADER(3, 3),
        ARM_VOID, 0,
        ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
        ARM_I64, 1, ARM_I64,
        ARM_I64, 2, ARM_I64, ARM_I64,
        ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 3, ARM_CONST, ARM_I64, 64, ARM_CONST, ARM_I64, 68,
        ARM_CALL, 3, 2, 0, 1, ARM_RETURN_VOID,
        1, 1, ARM_CALL, 4, 3, 0, 1, 2, ARM_RETURN, 3,
        1, 1, ARM_CALL, 5, 1, 0, ARM_RETURN, 1,
    };
    const char *symbols = "_start,clock,exit,coil_wasi_args_sizes_get,"
                          "coil_wasi_clock_time_get,coil_wasi_proc_exit";
    int64_t words = sizeof(prelude) / sizeof(*prelude);
    coil_handle h;
    if (!prelude_mode) {
        h = armature_compile_typed_v1(argv[1], names, group, n, flags);
    } else if (!strcmp(argv[3], "cached")) {
        coil_handle cache = armature_cache_new_v1(1024 * 1024);
        assert(cache);
        for (int pass = 0; pass < 2; ++pass) {
            h = armature_compile_typed_debug_cached_v1(cache, argv[1], symbols, prelude, words,
                                                      flags, "0\t-1\t1\t1\tentry.coil\n");
            if (!pass) assert(h && armature_size_v1(h) > 0 && coil_handle_release(h));
        }
        assert(armature_cache_hits_v1(cache) == 3 && coil_handle_release(cache));
    } else {
        h = armature_compile_typed_v1(argv[1], symbols, prelude, words, flags);
    }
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
