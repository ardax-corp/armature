// Compare the cache-enabled host API with fresh serial lowering on one runtime.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
#define BUDGET (1024 * 1024)
static const char names[] = "entry,leaf,stop,callback_type";
static int64_t group[] = {
    ARM_FFI_HEADER(3, 1),
    ARM_I64, 2, ARM_I64, ARM_I64,
    ARM_I64, 1, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    ARM_I64, 1, ARM_I64,
    1, 2, ARM_CALL, 1, 1, 0, ARM_INDIRECT, 1, 3, 1, 2, ARM_RETURN, 3,
    1, 2, ARM_CONST, ARM_I64, 5, ARM_ADD, 0, 1, ARM_RETURN, 2,
    1, 0, ARM_TRAP, 0, 1,
};
static const char first[] =
    "0\t23\t10\t2\tfirst.coil\n0\t27\t11\t4\tfirst.coil\n2\t46\t22\t1\tfirst.coil\n";
static const char moved[] =
    "0\t23\t31\t3\tmoved.coil\n0\t27\t42\t2\tmoved.coil\n2\t46\t50\t6\tmoved.coil\n";

static void counts(coil_handle cache, int64_t hits, int64_t misses) {
    assert(armature_cache_hits_v1(cache) == hits);
    assert(armature_cache_misses_v1(cache) == misses);
}

static void clear(coil_handle cache) {
    armature_cache_clear_v1(cache);
    counts(cache, 0, 0);
    assert(armature_cache_size_v1(cache) == 0);
    assert(armature_cache_write_failures_v1(cache) == 0);
}

static void compare(coil_handle cache, const char *arch, int flags, int workers,
                    const char *locations, int new_hits, int new_misses) {
    int64_t hits = armature_cache_hits_v1(cache), misses = armature_cache_misses_v1(cache);
    int64_t options = flags | ARM_TYPED_JOBS(workers);
    coil_handle plain, cached;
    if (locations) {
        plain = armature_compile_typed_debug_v1(arch, names, group, COUNT(group), flags, locations);
        cached = armature_compile_typed_debug_cached_v1(cache, arch, names, group, COUNT(group),
                                                        options, locations);
    } else {
        plain = armature_compile_typed_v1(arch, names, group, COUNT(group), flags);
        cached = armature_compile_typed_cached_v1(cache, arch, names, group, COUNT(group), options);
    }
    assert(plain && cached);
    int64_t n = armature_size_v1(plain);
    if (n <= 0 || armature_size_v1(cached) <= 0) {
        fprintf(stderr, "%s flags %d workers %d: %s\n", arch, flags, workers,
                armature_error_v1(n <= 0 ? plain : cached));
        abort();
    }
    assert(armature_size_v1(cached) == n);
    void *a = malloc(n), *b = malloc(n);
    assert(a && b);
    assert(armature_copy_v1(plain, a, n) == n && armature_copy_v1(cached, b, n) == n);
    assert(!memcmp(a, b, n));
    free(a);
    free(b);
    assert(coil_handle_release(plain) && coil_handle_release(cached));
    counts(cache, hits + new_hits, misses + new_misses);
}

int main(void) {
    assert(group[23] == ARM_CALL && group[27] == ARM_INDIRECT && group[46] == ARM_TRAP);
    assert(group[38] == 5);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_stats before, after;
    coil_runtime_stats(runtime, &before);
    coil_handle cache = armature_cache_new_v1(BUDGET);
    assert(cache);
    counts(cache, 0, 0);
    assert(armature_cache_size_v1(cache) == 0);
    assert(armature_cache_write_failures_v1(cache) == 0);

    // Scheduling is independent of the target, optimization and unwind settings.
    for (int flags = 0; flags <= 3; ++flags) {
        compare(cache, "x86_64", flags, 0, NULL, 0, 3);
        compare(cache, "x86_64", flags, 3, NULL, 3, 0);
    }
    counts(cache, 12, 12);
    // A cache hit for an earlier definition cannot mask a bad later body.
    coil_handle bad = armature_compile_typed_cached_v1(cache, "x86_64", names, group,
                                                       COUNT(group) - 1, ARM_TYPED_JOBS(3) | 3);
    assert(bad && !armature_size_v1(bad) && strstr(armature_error_v1(bad), "truncated"));
    assert(coil_handle_release(bad));
    counts(cache, 14, 12);
    compare(cache, "aarch64", 3, 2, NULL, 0, 3);
    compare(cache, "aarch64", 3, 1, NULL, 3, 0);
    // Editing the leaf doesn't invalidate callers or unrelated definitions.
    group[38] = 17;
    compare(cache, "x86_64", 3, 2, NULL, 2, 1);
    group[38] = 5;
    compare(cache, "x86_64", 3, 1, NULL, 3, 0);

    assert(armature_cache_write_failures_v1(cache) == 0);
    clear(cache);
    // ARM64 COFF supports cached typed bodies without CodeView sidecars.
    compare(cache, "aarch64-windows", 3, 3, NULL, 0, 3);
    compare(cache, "aarch64-windows", 3, 0, NULL, 3, 0);
    clear(cache);
    const char *targets[] = {"x86_64", "aarch64", "riscv64", "riscv64+v",
                             "x86_64-macos", "aarch64-macos", "x86_64-windows",
                             "aarch64-linux-android", "x86_64-linux-android",
                             "x86_64-freebsd", "aarch64-freebsd",
                             "aarch64-apple-ios", "aarch64-apple-ios-sim"};
    for (int i = 0; i < COUNT(targets); ++i) {
        compare(cache, targets[i], 3, 3, first, 0, 3);
        int64_t size = armature_cache_size_v1(cache);
        assert(size > 0 && size <= BUDGET);
        // Change only the sidecar. Direct calls, indirect calls and traps
        // must all resolve against the current locations on a hit.
        compare(cache, targets[i], 3, 0, moved, 3, 0);
        assert(armature_cache_size_v1(cache) == size);
    }
    assert(armature_cache_write_failures_v1(cache) == 0);
    clear(cache);
    compare(cache, "x86_64", 3, 2, first, 0, 3);
    // A warm body still needs a valid current source map.
    bad = armature_compile_typed_debug_cached_v1(cache, "x86_64", names, group, COUNT(group),
                                                 3, "not a map");
    assert(bad && !armature_size_v1(bad) && strstr(armature_error_v1(bad), "source map"));
    assert(coil_handle_release(bad));
    counts(cache, 3, 3);
    assert(coil_handle_release(cache));

    // A budget below one encoded body still permits compilation.
    coil_handle tiny = armature_cache_new_v1(1);
    assert(tiny);
    compare(tiny, "x86_64", 0, 3, NULL, 0, 3);
    compare(tiny, "x86_64", 0, 0, NULL, 0, 3);
    assert(armature_cache_size_v1(tiny) == 0);
    assert(armature_cache_write_failures_v1(tiny) == 6);
    clear(tiny);
    assert(coil_handle_release(tiny));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_stats(runtime, &after);
    assert(after.handles == before.handles);
    coil_runtime_free(runtime);
    puts("typed cache passed (cold, warm, edited, remapped and bounded)");
    return 0;
}
