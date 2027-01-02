// The same source supplies a C runtime shim to emcc and a typed producer
// to the build host. Each side compiles only its own entry points.
#ifdef __EMSCRIPTEN__
int coil_wasi_sched_yield(void) { return 42; }
#else
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define SIG ARM_I64, 0, ARM_I64, 0, ARM_I64, 1, ARM_I64, ARM_I64, 0, \
            ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64
static int64_t group[] = {
    ARM_FFI_HEADER(5, 5), SIG, SIG,
    1, 1, ARM_CALL, 5, 0, ARM_RETURN, 0,
    1, 1, ARM_CALL, 6, 0, ARM_RETURN, 0,
    1, 1, ARM_CALL, 7, 1, 0, ARM_RETURN, 1,
    1, 1, ARM_CALL, 8, 0, ARM_RETURN, 0,
    1, 1, ARM_CALL, 9, 3, 0, 1, 2, ARM_RETURN, 3,
};

int main(void) {
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_handle h = armature_compile_typed_v1("wasm32-unknown-emscripten",
        "run,pages,grow,sp,fill,coil_wasi_sched_yield,coil_wasm_pages,coil_wasm_grow,"
        "coil_wasm_sp,coil_wasm_fill", group, sizeof(group) / sizeof(*group), 1);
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
#endif
