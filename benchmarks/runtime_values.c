// Link the generated trial object against a separate real Coil runtime.
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include "runtime_values.h"
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int64_t trial(int64_t value, _Bool shared);
enum { initial_sum = 136 };

// Public buffer requests include Coil's private owner word and may arrive
// on other threads. They do not count object heap chunks or C allocations.
static _Atomic uint64_t allocs, resizes, frees, requested;
static uint64_t releases;
static _Atomic uint64_t live_bytes, peak_bytes;

static void grow(size_t bytes) {
    uint64_t live = atomic_fetch_add_explicit(&live_bytes, bytes, memory_order_relaxed) + bytes;
    uint64_t peak = atomic_load_explicit(&peak_bytes, memory_order_relaxed);
    while (peak < live && !atomic_compare_exchange_weak_explicit(
        &peak_bytes, &peak, live, memory_order_relaxed, memory_order_relaxed)) {}
}

static void *take(size_t n, void *user) {
    (void)user;
    atomic_fetch_add_explicit(&allocs, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&requested, n, memory_order_relaxed);
    void *p = malloc(n);
    if (p) grow(n);
    return p;
}

static void *change(void *ptr, size_t old, size_t n, void *user) {
    (void)user;
    atomic_fetch_add_explicit(&resizes, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&requested, n, memory_order_relaxed);
    void *p = realloc(ptr, n);
    if (p) {
        if (n > old) grow(n - old);
        else atomic_fetch_sub_explicit(&live_bytes, old - n, memory_order_relaxed);
    }
    return p;
}

static void give(void *ptr, size_t n, void *user) {
    (void)user;
    atomic_fetch_sub_explicit(&live_bytes, n, memory_order_relaxed);
    atomic_fetch_add_explicit(&frees, 1, memory_order_relaxed);
    free(ptr);
}

void values_release(coil_handle owner) {
    assert(coil_handle_release(owner));
    ++releases;
}

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static uint64_t peak_kib(void) {
    FILE *status = fopen("/proc/self/status", "r");
    assert(status);
    char line[256];
    uint64_t peak = 0;
    while (fgets(line, sizeof(line), status))
        if (sscanf(line, "VmHWM: %" SCNu64, &peak) == 1) break;
    fclose(status);
    assert(peak);
    return peak;
}

static void validate(coil_runtime *rt) {
    // Check both sums separately. The generated driver returns their sum.
    coil_handle live = values_new();
    coil_handle old = values_snapshot(live);
    assert(live && old && old != live);
    int64_t x = INT64_C(0x100000001);
    values_append(live, x);
    assert(values_length(live) == 17 && values_sum(live) == initial_sum + x);
    assert(values_length(old) == 16 && values_sum(old) == initial_sum);
    values_release(live);
    assert(values_sum(old) == initial_sum);
    values_release(old);
    for (int i = 0; i < 128; ++i) {
        int64_t value = (i % 4 < 2 ? -x : x) + i;
        assert(trial(value, i % 2) == value + initial_sum * (1 + i % 2));
        coil_stats stats;
        coil_runtime_stats(rt, &stats);
        assert(!stats.handles && !coil_runtime_panicked(rt));
    }
    coil_runtime_collect(rt);
    assert(values_snapshots() == 65 && values_destroyed() == 194 && releases == 194);
}

int main(int argc, char **argv) {
    if (argc != 3 || (strcmp(argv[1], "unique") && strcmp(argv[1], "shared"))) return 2;
    char *end;
    errno = 0;
    int64_t count = strtoll(argv[2], &end, 10);
    if (errno || *end || count <= 0 || count > 1000000000) return 2;
    _Bool shared = !strcmp(argv[1], "shared");
    assert(coil_set_worker_threads(0));
    assert(coil_set_buffer_allocator(take, change, give, NULL));
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    validate(rt);
    values_begin();

    coil_stats before, after;
    int64_t snapshots = values_snapshots(), destroyed = values_destroyed();
    coil_runtime_stats(rt, &before);
    assert(!before.handles);
    uint64_t a = allocs, r = resizes, f = frees, bytes = requested;
    releases = 0;
    int64_t sum = 0;
    uint64_t baseline = live_bytes;
    peak_bytes = baseline;
    uint64_t start = now();
    for (int64_t i = 0; i < count; ++i) sum += trial(i, shared);
    uint64_t elapsed = now() - start;
    uint64_t peak = peak_bytes;
    a = allocs - a;
    r = resizes - r;
    f = frees - f;
    bytes = requested - bytes;
    assert(sum == count * (count - 1) / 2 + count * initial_sum * (1 + shared));

    coil_runtime_stats(rt, &after);
    assert(!after.handles && !coil_runtime_panicked(rt));
    uint64_t collections = after.collections - before.collections;
    coil_runtime_collect(rt);
    snapshots = values_snapshots() - snapshots;
    destroyed = values_destroyed() - destroyed;
    coil_runtime_stats(rt, &after);
    assert(snapshots == count * shared && destroyed == count + snapshots);
    assert(releases == (uint64_t)destroyed);
    assert(!after.handles && !coil_runtime_panicked(rt));
    assert(after.live_objects <= before.live_objects && after.heap_bytes <= before.heap_bytes);
    coil_runtime_free(rt);
    assert(allocs == frees && live_bytes == 0);

    printf("{\"runtime_ns\":%" PRIu64 ",\"sum\":%" PRId64 ",\"peak_rss_kib\":%" PRIu64
           ",\"snapshots\":%" PRId64 ",\"releases\":%" PRIu64 ",\"destroyed\":%" PRId64
           ",\"buffer_allocs\":%" PRIu64 ",\"buffer_resizes\":%" PRIu64
           ",\"buffer_frees\":%" PRIu64 ",\"requested_bytes\":%" PRIu64
           ",\"buffer_baseline_bytes\":%" PRIu64 ",\"buffer_peak_bytes\":%" PRIu64
           ",\"collections\":%" PRIu64 ",\"heap_before\":%" PRIu64 ",\"heap_after\":%" PRIu64
           ",\"live_objects\":%" PRIu64 ",\"handles\":%" PRIu64 "}\n",
           elapsed, sum, peak_kib(), snapshots, releases, destroyed, a, r, f, bytes,
           baseline, peak, collections, before.heap_bytes, after.heap_bytes, after.live_objects, after.handles);
}
