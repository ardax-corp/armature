// Feed the public wire format to the release shared library. Node consumes
// the returned bytes directly, with no object linker or host ABI adapter.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAIR ARM_PAIR(ARM_I64, ARM_I64)
#define COMPACT ARM_PAIR(ARM_I32, ARM_F32)
static const char names[] = "checked,relay,sum,wide,compact,lookup,offset,values";
static int64_t group[] = {
    0x41524d54, 1, 34, ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS |
    ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_F32_PAIRS | ARM_FEATURE_CHECKED |
    ARM_FEATURE_GUARD_STATUS | ARM_FEATURE_I128 | ARM_FEATURE_TABLES | ARM_FEATURE_MEMORY,
    0, 6, 1, 1,
    3, 42, INT64_MIN, -19,
    PAIR, 2, ARM_I64, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    ARM_I64, 1, PAIR,
    ARM_I128, 2, ARM_I128, ARM_I128,
    COMPACT, 1, COMPACT,
    ARM_I64, 1, ARM_I64,
    ARM_I64, 1, ARM_I64,

    1, 3, ARM_CHECKED, ARM_ADD, 0, 1, 123, ARM_GUARD_STATUS,
          ARM_CONST, ARM_I64, 0, ARM_MAKE_PAIR, 2, 3, ARM_RETURN, 4,
    1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CALL, 2, 1, 2, ARM_RETURN, 3,
    1, 3, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_ADD, 1, 2, ARM_RETURN, 3,
    1, 1, ARM_ADD, 0, 1, ARM_RETURN, 2,
    1, 3, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_MAKE_PAIR, 1, 2, ARM_RETURN, 3,
    1, 4, ARM_TABLE, 0, ARM_CALL, 6, 1, 0, ARM_ADD, 1, 2,
          ARM_LOAD, ARM_I64, 3, 0, ARM_RETURN, 4,
};

static void reject(int64_t count, int flags) {
    coil_handle h = armature_compile_typed_v1("wasm32", names, group, count, flags);
    assert(h && !armature_size_v1(h) && *armature_error_v1(h));
    assert(coil_handle_release(h));
}

int main(int argc, char **argv) {
    assert(argc == 2 || argc == 3);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = ARM_ALLOW_MEMORY | atoi(argv[1]);
    int64_t count = sizeof(group) / sizeof(*group);
    reject(count, 0);
    reject(count, flags | 2);
    reject(count - 1, flags);
    // Wide division expands into new blocks. The owner and call IDs both
    // change before the exception handler is emitted.
    int64_t wide[] = {
        ARM_CLEANUP_HEADER(1, 2, 2),
        ARM_I64, 3, ARM_I128, ARM_I128, ARM_OWNER,
        ARM_I64, 1, ARM_I64,
        ARM_VOID, 1, ARM_OWNER,
        1, 4, ARM_UDIV, 0, 1, ARM_WORD128, 3, 0,
        ARM_CALL, 1, 1, 4, ARM_CALL, 2, 1, 2, ARM_RETURN, 5,
    };
    wide[3] |= ARM_FEATURE_I128;
    coil_handle h;
    if (argc == 2) {
        h = armature_compile_typed_v1("wasm32", names, group, count, flags);
    } else if (!strcmp(argv[2], "object")) {
        int64_t increment[] = {
            ARM_SCALAR_HEADER(1), ARM_I32, 1, ARM_I32,
            1, 2, ARM_CONST, ARM_I32, 1, ARM_ADD, 0, 1, ARM_RETURN, 2,
        };
        h = armature_compile_typed_v1("wasm32-object", "increment", increment,
                                      sizeof(increment) / sizeof(*increment), flags);
    } else {
        assert(!strcmp(argv[2], "wide"));
        h = armature_compile_typed_v1("wasm32", "divide,accept,drop_ref", wide,
                                      sizeof(wide) / sizeof(*wide), flags | 2);
    }
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}
