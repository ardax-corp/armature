// Link only into the separate Linux probe. Count calls from the packaged
// object, including its runtime. Do not intercept shared library internals.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>
#include <stdatomic.h>

static _Atomic uint64_t calls, requested;

static void record(size_t size) {
    atomic_fetch_add_explicit(&calls, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&requested, size, memory_order_relaxed);
}

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);

void *__wrap_malloc(size_t size) {
    record(size);
    return __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size) {
    record(count * size);
    return __real_calloc(count, size);
}

void *__wrap_realloc(void *old, size_t size) {
    record(size);
    return __real_realloc(old, size);
}

__attribute__((destructor))
static void report(void) {
    fprintf(stderr, "allocation calls %" PRIu64 "\n", atomic_load(&calls));
    fprintf(stderr, "allocation bytes %" PRIu64 "\n", atomic_load(&requested));
}
