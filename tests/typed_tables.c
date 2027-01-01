// Compile two named read-only tables, with a fixed C import before their names.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
static const char names[] = "lookup,scale,host_offset,lookup_bits,scale_bits";
static int64_t group[] = {
    0x41524d54, 1, 34, ARM_FEATURE_SCALARS | ARM_FEATURE_MEMORY | ARM_FEATURE_FFI |
        ARM_FEATURE_TABLES, 0, 2, 1, 2,
    3, INT64_MIN, 0x1122334455667788LL, -19,
    2, INT64_MIN, 0x3ff8000000000000LL,
    ARM_I64, 1, ARM_I64, ARM_F64, 1, ARM_F64, ARM_I64, 1, ARM_I64,
    1, 4, ARM_TABLE, 0, ARM_CALL, 2, 1, 0, ARM_ADD, 1, 2,
          ARM_LOAD, ARM_I64, 3, 0, ARM_RETURN, 4,
    1, 3, ARM_TABLE, 1, ARM_LOAD, ARM_F64, 1, 8, ARM_FMUL, 0, 2, ARM_RETURN, 3,
};

static void reject(const char *symbols, int64_t *words, int64_t n, int flags) {
    coil_handle h = armature_compile_typed_v1("x86_64", symbols, words, n, flags);
    assert(h && !armature_size_v1(h) && *armature_error_v1(h));
    assert(coil_handle_release(h));
}

static void contracts(void) {
    int64_t words[] = {
        ARM_TABLE_HEADER(1, 1), 1, 42, ARM_I64, 0, 1, 1, ARM_TABLE, 0, ARM_RETURN, 0,
    };
    const char *symbols = "addr,values";
    assert(words[13] == ARM_TABLE);
    coil_handle h = armature_compile_typed_v1("x86_64", symbols, words, COUNT(words), ARM_ALLOW_MEMORY);
    assert(h && armature_size_v1(h) > 0 && coil_handle_release(h));
    coil_handle (*closed[])(const char *, const char *, void *, int64_t, int64_t) = {
        armature_compile_typed_text_v1, armature_compile_typed_group_v1,
        armature_compile_typed_leaves_v1,
    };
    for (int i = 0; i < COUNT(closed); ++i) {
        h = closed[i]("x86_64", symbols, words, COUNT(words), ARM_ALLOW_MEMORY);
        assert(h && !armature_size_v1(h) && *armature_error_v1(h));
        assert(coil_handle_release(h));
    }
    reject(symbols, words, COUNT(words), 0);
    reject("addr", words, COUNT(words), ARM_ALLOW_MEMORY);
    reject("addr,addr", words, COUNT(words), ARM_ALLOW_MEMORY);
    reject(symbols, words, 8, ARM_ALLOW_MEMORY);
    // Reject invalid versions, features, counts and indices before emitting any object.
    const int64_t mutations[][2] = {
        {2, 33}, {3, ARM_FEATURE_SCALARS | ARM_FEATURE_TABLES},
        {6, -1}, {6, 0}, {6, INT64_MAX}, {7, -1}, {7, 0}, {7, INT64_MAX}, {14, -1}, {14, 1},
    };
    for (int i = 0; i < COUNT(mutations); ++i) {
        int64_t at = mutations[i][0], saved = words[at];
        words[at] = mutations[i][1];
        reject(symbols, words, COUNT(words), ARM_ALLOW_MEMORY);
        words[at] = saved;
    }
    // Table symbols must never be callable as if they had function signatures.
    int64_t call[] = {
        ARM_TABLE_HEADER(1, 1), 1, 42, ARM_I64, 0, 1, 1, ARM_CALL, 1, 0, ARM_RETURN, 0,
    };
    reject(symbols, call, COUNT(call), ARM_ALLOW_MEMORY);
    int64_t missing[] = {
        ARM_MEMORY_HEADER(1, 0), ARM_I64, 0, 1, 1, ARM_TABLE, 0, ARM_RETURN, 0,
    };
    reject("addr", missing, COUNT(missing), ARM_ALLOW_MEMORY);
}

static void check(coil_handle h) {
    assert(h);
    if (armature_size_v1(h) <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
        abort();
    }
}

int main(int argc, char **argv) {
    assert(argc == 3);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = atoi(argv[2]) | ARM_ALLOW_MEMORY;
    if (!strcmp(argv[1], "x86_64")) contracts();
    coil_handle h = armature_compile_typed_v1(argv[1], names, group, COUNT(group), flags);
    check(h);
    int64_t size = armature_size_v1(h);
    void *bytes = malloc(size), *other = malloc(size);
    assert(bytes && other && armature_copy_v1(h, bytes, size) == size);
    assert(coil_handle_release(h));

    // Cached code references symbols. Rebuild data from the current payload on a hit.
    coil_handle cache = armature_cache_new_v1(1024 * 1024);
    assert(cache);
    for (int pass = 0; pass < 2; ++pass) {
        group[10] ^= 1;
        h = armature_compile_typed_cached_v1(cache, argv[1], names, group, COUNT(group),
                                             flags | ARM_TYPED_JOBS(2));
        check(h);
        assert(armature_size_v1(h) == size && armature_copy_v1(h, other, size) == size);
        assert((memcmp(bytes, other, size) == 0) == (pass == 1));
        assert(coil_handle_release(h));
    }
    assert(armature_cache_hits_v1(cache) == 2 && coil_handle_release(cache));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, size, stdout) == (size_t)size);
    free(other);
    free(bytes);
    return 0;
}
