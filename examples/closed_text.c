// A Linux C host for two position-independent functions. Only the compiler
// needs a Coil runtime. The installed functions depend solely on each other.
#include "armature.h"
#include "typed.h"
#include "linux_jit.h"
#include <inttypes.h>
#include <stdio.h>

typedef int64_t (*Binary)(int64_t, int64_t);

static int64_t words[] = {
    ARM_TYPED_HEADER(2),
    ARM_I64, 2, ARM_I64, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    // sum_of_squares(x, y) = product(x, x) + product(y, y)
    1, 3, ARM_CALL, 1, 2, 0, 0, ARM_CALL, 1, 2, 1, 1, ARM_ADD, 2, 3, ARM_RETURN, 4,
    // product(x, y) = x * y
    1, 1, ARM_MUL, 0, 1, ARM_RETURN, 2,
};

int main(void) {
    const char *target;
    switch (armature_jit_machine()) {
    case 62: target = "x86_64"; break;
    case 183: target = "aarch64"; break;
    case 243: target = "riscv64"; break;
    default: return 1;
    }
    int64_t page = armature_jit_page();
    if (page <= 0) return 1;
    coil_runtime *runtime = coil_runtime_new();
    if (!runtime) return 1;
    coil_handle result = armature_compile_typed_group_v1(
        target, "sum_of_squares,product", words, sizeof words / sizeof words[0], 1);
    int status = 1;
    int64_t base[2] = {0, 0}, size = 0;
    if (!result) goto done;
    int64_t bytes = armature_size_v1(result);
    if (bytes <= 0) {
        const char *error = armature_error_v1(result);
        fprintf(stderr, "%s\n", error ? error : "compilation failed");
        goto done;
    }
    // This host reserves a 4 KiB budget for each top-level invocation.
    // The bound for sum_of_squares already accounts for its product calls.
    for (int i = 0; i < 2; ++i) {
        int64_t depth = armature_group_stack_v1(result, i);
        if (depth < 0 || depth > 4096) {
            fprintf(stderr, "invalid or excessive stack bound for entry %d\n", i);
            goto done;
        }
    }
    int64_t sum = armature_entry_offset_v1(result, 0);
    int64_t mul = armature_entry_offset_v1(result, 1);
    if (sum < 0 || sum >= bytes || mul < 0 || mul >= bytes || bytes > INT64_MAX - page)
        goto done;
    size = (bytes + page - 1) & -page;
    // Each copy is writable during installation, then read-only and executable.
    for (int i = 0; i < 2; ++i) {
        base[i] = armature_jit_reserve(size);
        if (base[i] <= 0) {
            fprintf(stderr, "JIT reservation failed (%" PRId64 ")\n", base[i]);
            goto done;
        }
        if (armature_copy_v1(result, (void *)(uintptr_t)base[i], bytes) != bytes ||
            armature_jit_publish(base[i], size, size, size) != 0) goto done;
    }
    coil_handle_release(result);
    result = 0;
    coil_runtime_free(runtime);
    runtime = NULL;

    for (int i = 0; i < 2; ++i) {
        Binary sum_of_squares = (Binary)(uintptr_t)(base[i] + sum);
        Binary product = (Binary)(uintptr_t)(base[i] + mul);
        if (sum_of_squares(3, 4) != 25 || product(-7, 6) != -42) goto done;
    }
    puts("Both copies returned 25 and -42");
    status = 0;
done:
    if (result) coil_handle_release(result);
    if (runtime) coil_runtime_free(runtime);
    for (int i = 0; i < 2; ++i)
        if (base[i] > 0 && armature_jit_release(base[i], size) != 0) status = 1;
    return status;
}
