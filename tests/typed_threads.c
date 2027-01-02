#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define WORD ARM_I64
#define UNARY WORD, 1, WORD
#define BINARY WORD, 2, WORD, WORD
#define TERNARY WORD, 3, WORD, WORD, WORD
#define CALL1(id) 1, 1, ARM_CALL, id, 1, 0, ARM_RETURN, 1
#define CALL3(id) 1, 1, ARM_CALL, id, 3, 0, 1, 2, ARM_RETURN, 3

static const char names[] =
    "wasi_thread_start,spawn,wait,notify,pages,grow,copy,fill,"
    "visit,coil_wasm_spawn,coil_wasm_wait,coil_wasm_notify,"
    "coil_wasm_pages,coil_wasm_grow,coil_wasm_copy,coil_wasm_fill,initial";
static int64_t group[] = {
    0x41524d54, 1, 34, ARM_FEATURE_SCALARS | ARM_FEATURE_MEMORY | ARM_FEATURE_FFI |
        ARM_FEATURE_TABLES | ARM_FEATURE_SLOTS, 0, 8, 8, 1,
    1, 123,
    ARM_VOID, 2, ARM_I32, ARM_I32, UNARY, TERNARY, BINARY, WORD, 0, UNARY, TERNARY, TERNARY,
    ARM_VOID, 3, ARM_I32, ARM_I32, WORD, UNARY, TERNARY, BINARY, WORD, 0, UNARY, TERNARY, TERNARY,
    1, 2, ARM_SLOT, 16, 16, ARM_CALL, 8, 3, 0, 1, 2, ARM_RETURN_VOID,
    CALL1(9), CALL3(10),
    1, 1, ARM_CALL, 11, 2, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_CALL, 12, 0, ARM_RETURN, 0,
    CALL1(13), CALL3(14), CALL3(15),
};

int main(int argc, char **argv) {
    assert(argc == 2);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_handle h = armature_compile_typed_v1("wasm32-wasip1-threads", names, group,
        sizeof(group) / sizeof(*group), ARM_ALLOW_MEMORY | atoi(argv[1]));
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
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
