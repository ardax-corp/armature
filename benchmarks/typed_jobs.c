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

int main(void) {
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    bench(2);
    bench(MAX_NODES);
    coil_runtime_free(runtime);
}
