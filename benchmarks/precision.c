// Linux. Link once with the complete object from testing/precision.coil.
// Use -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free.
// Each process validates one case and runs one timed sample.
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct pair { int scale; float value; };
_Static_assert(sizeof(struct pair) == 8 && offsetof(struct pair, value) == 4,
               "expected I32 then F32");

typedef float reduction(struct pair *, int, float);
typedef float carried(int, float, float);
typedef float fields(float, const struct pair *, float);
extern reduction stack_single, ssa_single, stack_wide, ssa_wide;
extern carried stack_carried, ssa_carried;
extern fields stack_call1, ssa_call1, stack_call8, ssa_call8;

// Single-threaded probe. Count requests from the linked objects only.
// Calls internal to shared libraries do not cross these wrappers.
static volatile int measuring;
static uint64_t alloc_calls, requested_bytes, free_calls;

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);

void *__wrap_malloc(size_t bytes) {
    if (measuring) {
        ++alloc_calls;
        requested_bytes += bytes;
    }
    return __real_malloc(bytes);
}

void *__wrap_calloc(size_t count, size_t bytes) {
    if (measuring) {
        ++alloc_calls;
        requested_bytes += count * bytes;
    }
    return __real_calloc(count, bytes);
}

void *__wrap_realloc(void *ptr, size_t bytes) {
    if (measuring) {
        ++alloc_calls;
        requested_bytes += bytes;
    }
    return __real_realloc(ptr, bytes);
}

void __wrap_free(void *ptr) {
    if (measuring) ++free_calls;
    __real_free(ptr);
}

static uint64_t resets;
float reset_pairs(struct pair *p, float seed) {
    ++resets;
    memset(p, 0, 24 * sizeof(*p));
    return seed + 0.25f;
}

enum { samples = 128 };
struct input {
    struct pair pairs[24];
    int count;
    float start, delta;
};

struct operation {
    const char *name;
    reduction *reduce[2];
    carried *loop[2];
    fields *read[2];
    int width;
};

static const struct operation cases[] = {
    {.name = "single", .reduce = {stack_single, ssa_single}},
    {.name = "wide", .reduce = {stack_wide, ssa_wide}, .width = 64},
    {.name = "carried", .loop = {stack_carried, ssa_carried}},
    {.name = "call1", .read = {stack_call1, ssa_call1}, .width = 1},
    {.name = "call8", .read = {stack_call8, ssa_call8}, .width = 8},
};

// Prepare all inputs before timing. Explicitly round each reference term
// and addition, including the F32 seed before widening the accumulator.
static float prepare(const struct operation *op, struct input *in, int n) {
    struct pair *p = in->pairs;
    if (op->reduce[0]) {
        int k = n / 2;
        in->count = n % 2;
        in->start = k - 0.25f;
        for (int i = 0; i < 24; ++i) {
            p[i].scale = ((i + k) % 7) - 3;
            p[i].value = (i - 13) * 0.125f;
        }
        p[0] = (struct pair){1, 16777216.0f};
        p[1] = (struct pair){1, 1.0f};
        p[2] = (struct pair){1, -16777216.0f};
        volatile float sum = in->start + 0.25f;
        volatile double wide = sum;
        for (int i = 0; i < 24; ++i) {
            struct pair x = p[in->count ? 23 - i : i];
            volatile float term = x.scale * x.value;
            volatile double exact = (double)x.scale * x.value;
            sum += term;
            wide += exact;
        }
        return op->width == 64 ? (float)wide : sum;
    }
    if (op->loop[0]) {
        in->count = n;
        in->start = n % 2 ? 16777216.0f : -0.5f;
        in->delta = n % 3 ? 0.1f : -1.25f;
        volatile float sum = in->start;
        for (int i = n; i > 0; --i) {
            volatile float term = i * in->delta;
            sum += term;
        }
        return sum;
    }
    in->start = n - 45.0f;
    in->delta = n * -0.75f;
    volatile float sum = in->start;
    for (int i = 0; i < op->width; ++i) {
        p[i].scale = n * i - 21;
        p[i].value = (i - 3) * 0.1f;
        volatile float term = p[i].scale * p[i].value;
        sum += term;
    }
    return sum + in->delta;
}

static uint32_t bits(float value) {
    uint32_t word;
    memcpy(&word, &value, sizeof(word));
    return word;
}

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

// VmHWM excludes any pre-exec RSS inherited from the benchmark runner.
static uint64_t peak_kib(void) {
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) {
        perror("/proc/self/status");
        exit(EXIT_FAILURE);
    }
    char line[256];
    uint64_t peak = 0;
    while (fgets(line, sizeof(line), status)) {
        if (sscanf(line, "VmHWM: %" SCNu64, &peak) == 1) break;
    }
    fclose(status);
    if (!peak) {
        fputs("VmHWM unavailable\n", stderr);
        exit(EXIT_FAILURE);
    }
    return peak;
}

static int run(const struct operation *op, int mode, uint64_t iterations) {
    reduction *reduce = op->reduce[mode];
    carried *loop = op->loop[mode];
    fields *read = op->read[mode];
    struct input inputs[samples] = {0};
    struct pair scratch[24];
    for (int n = 0; n < samples; ++n) {
        struct input *in = &inputs[n];
        float expected = prepare(op, in, n);
        float actual;
        if (reduce) {
            memcpy(scratch, in->pairs, sizeof(scratch));
            actual = reduce(scratch, in->count, in->start);
            for (int i = 0; i < 24; ++i) {
                if (scratch[i].scale || bits(scratch[i].value)) return 1;
            }
        } else if (loop) {
            actual = loop(in->count, in->start, in->delta);
        } else {
            actual = read(in->start, in->pairs, in->delta);
        }
        if (bits(actual) != bits(expected)) {
            fprintf(stderr, "%s input %d: got %a, expected %a\n", op->name, n, actual, expected);
            return 1;
        }
    }
    if (resets != (reduce ? samples : 0)) return 1;
    resets = 0;
    uint64_t fingerprint = 0;
    uint64_t start = now();
    measuring = 1;
    for (uint64_t i = 0; i < iterations; ++i) {
        const struct input *in = &inputs[i % samples];
        float result;
        if (reduce) {
            // The generated reduction destroys its argument on every call.
            memcpy(scratch, in->pairs, sizeof(scratch));
            result = reduce(scratch, in->count, in->start);
        } else if (loop) {
            result = loop(in->count, in->start, in->delta);
        } else {
            result = read(in->start, in->pairs, in->delta);
        }
        fingerprint = fingerprint * 65599 + bits(result);
    }
    measuring = 0;
    uint64_t elapsed = now() - start;
    if (resets != (reduce ? iterations : 0)) return 1;
    printf("{\"runtime_ns\":%" PRIu64 ",\"peak_rss_kib\":%" PRIu64
           ",\"calls\":%" PRIu64 ",\"reset_calls\":%" PRIu64
           ",\"alloc_calls\":%" PRIu64 ",\"requested_bytes\":%" PRIu64
           ",\"free_calls\":%" PRIu64 ",\"fingerprint\":\"%016" PRIx64 "\"}\n",
           elapsed, peak_kib(), iterations, resets, alloc_calls, requested_bytes, free_calls, fingerprint);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && (!strcmp(argv[2], "stack") || !strcmp(argv[2], "ssa")) &&
        argv[3][0] >= '0' && argv[3][0] <= '9') {
        char *end;
        errno = 0;
        uintmax_t count = strtoumax(argv[3], &end, 10);
        if (!errno && !*end && count && count <= UINT64_MAX) {
            for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
                if (!strcmp(argv[1], cases[i].name))
                    return run(&cases[i], !strcmp(argv[2], "ssa"), count);
            }
        }
    }
    fprintf(stderr, "usage: %s single|wide|carried|call1|call8 stack|ssa ITERATIONS\n", argv[0]);
    return 2;
}
