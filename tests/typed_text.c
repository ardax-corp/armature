// The raw text API must distinguish closed code from an object or an open image.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
static int64_t code[] = {
    ARM_FFI_HEADER(2, 0),
    ARM_I64, 1, ARM_I64,
    ARM_I64, 1, ARM_I64,
    1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
    1, 2, ARM_CONST, ARM_I64, 5, ARM_ADD, 0, 1, ARM_RETURN, 2,
};

static void reject(const char *names, int64_t *words, int64_t count, int flags, const char *why) {
    coil_handle result = armature_compile_typed_text_v1("x86_64", names, words, count, flags);
    assert(result && armature_size_v1(result) == 0);
    const char *error = armature_error_v1(result);
    assert(error && *error && strstr(error, why));
    assert(armature_entry_offset_v1(result, 0) == -1);
    assert(coil_handle_release(result));
}

int main(void) {
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_stats before, after;
    coil_runtime_stats(runtime, &before);
    const char *names = "entry,leaf";
    const char *targets[] = {"x86_64", "aarch64", "riscv64", "riscv64+v"};
    for (int i = 0; i < COUNT(targets); ++i) {
        for (int opt = 0; opt <= 1; ++opt) {
            coil_handle result = armature_compile_typed_text_v1(targets[i], names, code, COUNT(code), opt);
            assert(result);
            int64_t n = armature_size_v1(result);
            int64_t first = armature_entry_offset_v1(result, 0);
            int64_t second = armature_entry_offset_v1(result, 1);
            assert(first == 0 && second > first && second % 16 == 0 && second < n);
            assert(armature_entry_offset_v1(result, -1) == -1);
            assert(armature_entry_offset_v1(result, 2) == -1);
            assert(armature_entry_offset_v1(result, INT64_MAX) == -1);
            void *bytes = malloc(n);
            assert(bytes && armature_copy_v1(result, bytes, n) == n);
            assert(armature_entry_offset_v1(result, 1) == second);
            // Changing the worker budget must not change layout or call patches.
            coil_handle parallel = armature_compile_typed_text_v1(
                targets[i], names, code, COUNT(code), opt | ARM_TYPED_JOBS(2));
            assert(parallel && armature_size_v1(parallel) == n);
            assert(armature_entry_offset_v1(parallel, 0) == first);
            assert(armature_entry_offset_v1(parallel, 1) == second);
            void *other = malloc(n);
            assert(other && armature_copy_v1(parallel, other, n) == n);
            assert(memcmp(bytes, other, n) == 0);
            free(other);
            free(bytes);
            assert(coil_handle_release(parallel));
            assert(coil_handle_release(result));
        }
    }
    coil_handle object = armature_compile_typed_v1("x86_64", names, code, COUNT(code), 0);
    assert(object && armature_size_v1(object) > 0);
    assert(armature_entry_offset_v1(object, 0) == -1);
    assert(coil_handle_release(object));

    reject(names, code, COUNT(code), 2, "unwind");
    reject(names, code, COUNT(code) - 1, 0, "");
    reject("entry,entry", code, COUNT(code), 0, "");
    reject("entry", code, COUNT(code), 0, "");
    // An unused import must also be rejected, even when no call needs patching.
    int64_t open[] = {
        ARM_FFI_HEADER(1, 1),
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 0, ARM_RETURN, 0,
    };
    reject(names, open, COUNT(open), 1, "import");
    int64_t external[] = {
        ARM_FFI_HEADER(1, 1),
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
    };
    reject(names, external, COUNT(external), 0, "import");
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_stats(runtime, &after);
    assert(before.handles == after.handles);
    coil_runtime_free(runtime);
    return 0;
}
