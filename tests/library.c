// Exercise the generated C interface without a subprocess per request.
#include "armature.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void rejected(coil_handle result, const char *why) {
    assert(result);
    assert(armature_size_v1(result) == 0);
    const char *message = armature_error_v1(result);
    assert(message && strstr(message, why));
    unsigned char untouched = 91;
    assert(!armature_copy_v1(result, &untouched, 1) && untouched == 91);
    assert(coil_handle_release(result));
}

int main(int argc, char **argv) {
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size > 10);
    rewind(f);
    unsigned char *data = malloc(size);
    assert(data && fread(data, 1, size, f) == (size_t)size);
    fclose(f);
    const char *names = argv[2];
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_handle first = armature_compile_v1("x86_64", names, data, size, "", 3);
    assert(first && !*armature_error_v1(first));
    int64_t n = armature_size_v1(first);
    assert(n > 0);
    unsigned char *out = malloc(n + 1);
    assert(out);
    memset(out, 91, n + 1);
    assert(!armature_copy_v1(first, out, n - 1));
    assert(!armature_copy_v1(first, NULL, n));
    for (int64_t i = 0; i <= n; ++i) assert(out[i] == 91);

    rejected(armature_compile_v1("unknown", names, data, size, "", 0), "architecture");
    rejected(armature_compile_v1("x86_64", names, NULL, size, "", 0), "nonempty");
    rejected(armature_compile_v1("x86_64", names, data, -1, "", 0), "nonempty");
    rejected(armature_compile_v1("x86_64", names, data, size, "", 4), "flags");
    rejected(armature_compile_v1("x86_64", names, data, size - 1, "", 0), "truncated");
    rejected(armature_compile_debug_v1("x86_64", names, data, size, "", 3, ""),
             "no recorded source lines");
    rejected(armature_compile_debug_v1("x86_64", names, data, size, "", 3, "bad"),
             "invalid archive source map");
    rejected(armature_compile_debug_v1("x86_64", names, data, size, "", 3, "9\t-1\t1\t1\tfake.coil\n"),
             "invalid source map body");
    // Warm up all four flag combinations. The only live handle at
    // either checkpoint should be the first, still uncopied result.
    coil_stats warm, after;
    for (int i = 0; i < 32; ++i) {
        coil_handle next = armature_compile_v1("aarch64", names, data, size, "", i & 3);
        assert(next && armature_size_v1(next) > 0);
        assert(coil_handle_release(next));
        if (i == 3) {
            coil_runtime_collect(runtime);
            coil_runtime_stats(runtime, &warm);
        }
    }
    coil_runtime_collect(runtime);
    coil_runtime_stats(runtime, &after);
    assert(warm.handles == 1 && after.handles == 1);
    assert(after.live_objects <= warm.live_objects && after.heap_bytes <= warm.heap_bytes);
    free(data);
    assert(armature_copy_v1(first, out, n) == n && out[n] == 91);
    assert(coil_handle_release(first));
    assert(!coil_handle_release(first));
    coil_stats stats;
    coil_runtime_stats(runtime, &stats);
    assert(!stats.handles && !coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(out, 1, n, stdout) == (size_t)n);
    free(out);
    return 0;
}
