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

static void reject_leaf(const char *names, int64_t *words, int64_t count, int flags, const char *why) {
    coil_handle h = armature_compile_typed_leaves_v1("x86_64", names, words, count, flags);
    assert(h && !armature_size_v1(h));
    assert(strstr(armature_error_v1(h), why));
    assert(armature_entry_offset_v1(h, 0) == -1 && armature_leaf_stack_v1(h, 0) == -1);
    assert(coil_handle_release(h));
}

static void reject_group(const char *names, int64_t *words, int64_t count, int flags, const char *why) {
    coil_handle h = armature_compile_typed_group_v1("x86_64", names, words, count, flags);
    assert(h && !armature_size_v1(h));
    assert(strstr(armature_error_v1(h), why));
    assert(armature_group_stack_v1(h, 0) == -1 && armature_entry_offset_v1(h, 0) == -1);
    assert(coil_handle_release(h));
}

// Exercise incoming stack arguments, a local live across calls, repeated
// edges, and a leaf large enough to distinguish max depth from a sum.
static void group_stack(const char *arch) {
    int64_t words[] = {
        ARM_SLOT_HEADER(3, 0),
        ARM_I64, 12, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
                     ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 3, ARM_SLOT, 4096, 16, ARM_STORE, 12, 4088, 11,
              ARM_LOAD, ARM_I64, 12, 4088, ARM_RETURN, 14,
        1, 6, ARM_SLOT, 1024, 16, ARM_STORE, 1, 1016, 0,
              ARM_CALL, 0, 12, 0,0,0,0,0,0,0,0,0,0,0,0,
              ARM_CALL, 0, 12, 3,3,3,3,3,3,3,3,3,3,3,3,
              ARM_LOAD, ARM_I64, 1, 1016, ARM_ADD, 4, 5, ARM_RETURN, 6,
        1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
    };
    coil_handle h = armature_compile_typed_group_v1(
        arch, "large,twice,outer", words, COUNT(words), ARM_ALLOW_MEMORY);
    assert(h && armature_size_v1(h) > 0);
    int64_t large = armature_group_stack_v1(h, 0);
    int64_t twice = armature_group_stack_v1(h, 1);
    int64_t outer = armature_group_stack_v1(h, 2);
    assert(large >= 4096);
    assert(twice >= large + 1024 + 4 * 8 && twice < large + 2048);
    assert(outer > twice);
    assert(armature_group_stack_v1(h, -1) == -1 && armature_group_stack_v1(h, 3) == -1);
    assert(armature_group_stack_v1(h, INT64_MAX) == -1);
    assert(armature_leaf_stack_v1(h, 0) == -1);
    assert(coil_handle_release(h));
}

static void leaves(const char *arch, int opt) {
    int64_t words[] = {
        ARM_SLOT_HEADER(3, 0),
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 0, ARM_RETURN, 0,
        1, 3, ARM_SLOT, 4096, 16, ARM_STORE, 1, 4088, 0,
              ARM_LOAD, ARM_I64, 1, 4088, ARM_RETURN, 3,
        1, 0, ARM_RETURN, 0,
    };
    coil_handle h = armature_compile_typed_leaves_v1(
        arch, "first,frame,last", words, COUNT(words), ARM_ALLOW_MEMORY | opt);
    assert(h && armature_size_v1(h) > 0);
    int64_t first = armature_entry_offset_v1(h, 0), second = armature_entry_offset_v1(h, 1);
    int64_t last = armature_entry_offset_v1(h, 2), n = armature_size_v1(h);
    assert(first == 0 && second > 0 && last > second && n - last == second);
    uint8_t *packed = malloc(n);
    assert(packed && armature_copy_v1(h, packed, n) == n);
    assert(!memcmp(packed, packed + last, second));
    // The ordinary image path uses the same encoders with aligned entries.
    coil_handle text = armature_compile_typed_text_v1(
        arch, "first,frame,last", words, COUNT(words), ARM_ALLOW_MEMORY | opt);
    assert(text && armature_size_v1(text) > 0);
    int64_t size = armature_size_v1(text);
    uint8_t *aligned = malloc(size);
    assert(aligned && armature_copy_v1(text, aligned, size) == size);
    for (int i = 0; i < 3; ++i) {
        int64_t from = armature_entry_offset_v1(h, i);
        int64_t end = i == 2 ? n : armature_entry_offset_v1(h, i + 1);
        int64_t at = armature_entry_offset_v1(text, i);
        assert(at >= 0 && end - from <= size - at);
        assert(!memcmp(packed + from, aligned + at, end - from));
    }
    free(aligned);
    assert(coil_handle_release(text));
    free(packed);
    assert(armature_group_stack_v1(h, 0) == -1);
    int64_t base = armature_leaf_stack_v1(h, 0);
    assert(base >= (!strcmp(arch, "x86_64") ? 8 : 0) && base <= 32);
    assert(armature_leaf_stack_v1(h, 2) == base);
    int64_t frame = armature_leaf_stack_v1(h, 1);
    // Optimizing may eliminate the slot entirely.
    assert(frame >= base && (opt || frame >= 4096 + base));
    assert(armature_leaf_stack_v1(h, -1) == -1 && armature_leaf_stack_v1(h, 3) == -1);
    assert(armature_leaf_stack_v1(h, INT64_MAX) == -1 && armature_entry_offset_v1(h, 3) == -1);
    assert(coil_handle_release(h));
}

int main(void) {
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_stats before, after;
    coil_runtime_stats(runtime, &before);
    const char *names = "entry,leaf";
    const char *targets[] = {"x86_64", "aarch64", "riscv64", "riscv64+v"};
    for (int i = 0; i < COUNT(targets); ++i) {
        group_stack(targets[i]);
        for (int opt = 0; opt <= 1; ++opt) {
            leaves(targets[i], opt);
            coil_handle result = armature_compile_typed_text_v1(targets[i], names, code, COUNT(code), opt);
            assert(result && armature_leaf_stack_v1(result, 0) == -1);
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
            coil_handle bounded = armature_compile_typed_group_v1(
                targets[i], names, code, COUNT(code), opt);
            assert(bounded && armature_size_v1(bounded) == n);
            assert(armature_entry_offset_v1(bounded, 0) == first);
            assert(armature_entry_offset_v1(bounded, 1) == second);
            assert(armature_group_stack_v1(result, 0) == -1);
            assert(armature_group_stack_v1(bounded, 0) > armature_group_stack_v1(bounded, 1));
            assert(armature_copy_v1(bounded, other, n) == n && memcmp(bytes, other, n) == 0);
            assert(coil_handle_release(bounded));
            free(other);
            free(bytes);
            assert(coil_handle_release(parallel));
            assert(coil_handle_release(result));
        }
    }
    coil_handle object = armature_compile_typed_v1("x86_64", names, code, COUNT(code), 0);
    assert(object && armature_size_v1(object) > 0);
    assert(armature_entry_offset_v1(object, 0) == -1);
    assert(armature_leaf_stack_v1(object, 0) == -1);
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
    reject_leaf(names, open, COUNT(open), 1, "import");
    reject_leaf(names, code, COUNT(code), 0, "cannot call");
    reject_leaf(names, code, COUNT(code), 2, "flags");
    reject_leaf(names, code, COUNT(code), ARM_TYPED_JOBS(2), "flags");
    int64_t indirect[] = {
        ARM_FFI_HEADER(1, 0), ARM_I64, 1, ARM_I64,
        1, 1, ARM_INDIRECT, 0, 0, 1, 0, ARM_RETURN, 1,
    };
    reject_leaf("indirect", indirect, COUNT(indirect), 0, "cannot call");
    int64_t trap[] = {
        ARM_FFI_HEADER(1, 0), ARM_I64, 1, ARM_I64,
        1, 0, ARM_TRAP, 0, 0,
    };
    reject_leaf("trap", trap, COUNT(trap), 0, "cannot trap");
    int64_t external[] = {
        ARM_FFI_HEADER(1, 1),
        ARM_I64, 1, ARM_I64,
        ARM_I64, 1, ARM_I64,
        1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
    };
    reject(names, external, COUNT(external), 0, "import");
    reject_group(names, external, COUNT(external), 0, "import");
    reject_group("indirect", indirect, COUNT(indirect), 0, "direct");
    reject_group("trap", trap, COUNT(trap), 0, "trap");
    reject_group(names, code, COUNT(code), 2, "flags");
    reject_group(names, code, COUNT(code), ARM_TYPED_JOBS(2), "flags");
    reject_group(names, code, COUNT(code) - 1, 0, "");
    int64_t recursive[] = {
        ARM_FFI_HEADER(2, 0), ARM_I64, 1, ARM_I64, ARM_I64, 1, ARM_I64,
        1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
        1, 1, ARM_CALL, 0, 1, 0, ARM_RETURN, 1,
    };
    reject_group(names, recursive, COUNT(recursive), 0, "recursive");
    coil_handle cycle = armature_compile_typed_text_v1("x86_64", names, recursive, COUNT(recursive), 0);
    assert(cycle && armature_size_v1(cycle) > 0 && armature_group_stack_v1(cycle, 0) == -1);
    assert(coil_handle_release(cycle));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_stats(runtime, &after);
    assert(before.handles == after.handles);
    coil_runtime_free(runtime);
    return 0;
}
