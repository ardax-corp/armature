// Time the public typed call with the same input and warmed runtime.
// Compile with assertions enabled. Every result is checked against serial.
#define _POSIX_C_SOURCE 200809L
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { FUNCTIONS = 128, SAMPLES = 7, MODES = 4, MAX_NODES = 128 };
static int64_t group[6 + FUNCTIONS * (8 + 3 * MAX_NODES)] = {ARM_SCALAR_HEADER(FUNCTIONS)};
static char names[FUNCTIONS * 8];

static int prepare(int nodes) {
    int word = 6, pos = 0;
    for (int i = 0; i < FUNCTIONS; i++) {
        pos += sprintf(names + pos, "%sf%d", i ? "," : "", i);
        group[word++] = ARM_I64;
        group[word++] = 2;
        group[word++] = ARM_I64;
        group[word++] = ARM_I64;
    }
    for (int i = 0; i < FUNCTIONS; i++) {
        group[word++] = 1;
        group[word++] = nodes;
        for (int j = 0; j < nodes; j++) {
            group[word++] = (i + j) % 2 ? ARM_XOR : ARM_ADD;
            group[word++] = j ? j + 1 : 0;
            group[word++] = 1;
        }
        group[word++] = ARM_RETURN;
        group[word++] = nodes + 1;
    }
    return word;
}

static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void bench(int nodes) {
    int count = prepare(nodes);
    int jobs[] = {0, 1, 2, 4};
    double times[MODES][SAMPLES];
    unsigned char *reference = NULL;
    int64_t size = 0;
    for (int round = 0; round <= SAMPLES; round++) {
        for (int i = 0; i < MODES; i++) {
            int mode = (i + round) % MODES;
            double start = now();
            coil_handle h = armature_compile_typed_v1("x86_64", names, group, count,
                                                      ARM_TYPED_JOBS(jobs[mode]) | 3);
            double elapsed = now() - start;
            if (round) times[mode][round - 1] = elapsed;
            if (!h || !armature_size_v1(h)) {
                fprintf(stderr, "%s\n", h ? armature_error_v1(h) : "no result");
                exit(1);
            }
            if (!reference) size = armature_size_v1(h);
            assert(size == armature_size_v1(h));
            unsigned char *bytes = malloc(size);
            assert(bytes && armature_copy_v1(h, bytes, size) == size);
            if (reference) {
                assert(memcmp(reference, bytes, size) == 0);
                free(bytes);
            } else {
                reference = bytes;
            }
            assert(coil_handle_release(h));
        }
    }
    free(reference);
    for (int i = 0; i < MODES; i++) {
        qsort(times[i], SAMPLES, sizeof(double), compare);
        printf("%3d functions %3d nodes each %7lld bytes jobs=%d median %.2f ms\n",
               FUNCTIONS, nodes, (long long)size, jobs[i], times[i][SAMPLES / 2]);
    }
}

// Use a distinct live literal in each graph to prevent duplicate hits
// inside a cold batch. The number of input nodes stays the same.
static void bench_cache(int nodes) {
    int count = prepare(nodes);
    for (int i = 0; i < FUNCTIONS; i++) {
        int offset = 6 + 4 * FUNCTIONS + i * (4 + 3 * nodes) + 2;
        group[offset] = ARM_CONST;
        group[offset + 1] = ARM_I64;
        group[offset + 2] = i + 2;
    }
    const int flags = ARM_TYPED_JOBS(2) | 3;
    coil_handle cache = armature_cache_new_v1(8 * 1024 * 1024);
    assert(cache);
    double times[3][SAMPLES];
    for (int round = 0; round <= SAMPLES; round++) {
        armature_cache_clear_v1(cache);
        unsigned char *reference = NULL;
        int64_t size = 0;
        for (int mode = 0; mode < 3; mode++) {
            double start = now();
            coil_handle h = mode
                ? armature_compile_typed_cached_v1(cache, "x86_64", names, group, count, flags)
                : armature_compile_typed_v1("x86_64", names, group, count, flags);
            double elapsed = now() - start;
            if (round) times[mode][round - 1] = elapsed;
            assert(h && armature_size_v1(h) > 0);
            if (!reference) size = armature_size_v1(h);
            assert(armature_size_v1(h) == size);
            unsigned char *bytes = malloc(size);
            assert(bytes && armature_copy_v1(h, bytes, size) == size);
            if (!reference) reference = bytes;
            else {
                assert(!memcmp(bytes, reference, size));
                free(bytes);
            }
            assert(coil_handle_release(h));
            assert(armature_cache_misses_v1(cache) == (mode ? FUNCTIONS : 0));
            assert(armature_cache_hits_v1(cache) == (mode == 2 ? FUNCTIONS : 0));
            assert(!armature_cache_write_failures_v1(cache));
        }
        free(reference);
    }
    printf("%d functions %d nodes each %lld cache bytes jobs=2", FUNCTIONS, nodes,
           (long long)armature_cache_size_v1(cache));
    const char *labels[] = {"uncached", "cold", "warm"};
    for (int mode = 0; mode < 3; mode++) {
        qsort(times[mode], SAMPLES, sizeof(double), compare);
        printf(" %s %.2f ms", labels[mode], times[mode][SAMPLES / 2]);
    }
    puts("");
    assert(coil_handle_release(cache));
}

int main(int argc, char **argv) {
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    if (argc == 2 && !strcmp(argv[1], "--cache")) {
        bench_cache(2);
        bench_cache(MAX_NODES);
    } else {
        assert(argc == 1);
        bench(2);
        bench(MAX_NODES);
    }
    coil_runtime_free(runtime);
}
