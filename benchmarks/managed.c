// The emitter and the timed executable are separate Linux processes.
// Only the emitter links to the Coil compiler adapter.
#define _POSIX_C_SOURCE 200809L
// Validation is part of the measurement contract, even in release builds.
#undef NDEBUG
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static uint64_t peak_kib(void) {
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) abort();
    char line[256];
    uint64_t peak = 0;
    while (fgets(line, sizeof(line), status))
        if (sscanf(line, "VmHWM: %" SCNu64, &peak) == 1) break;
    fclose(status);
    if (!peak) abort();
    return peak;
}

#ifdef EMIT_MANAGED
#include "armature.h"
#include "typed.h"

#ifdef COIL_VALUES
// The snapshot and the original are different owning handles. The
// snapshot has to observe the pre-append data even after mutation.
static const char names[] = "trial,values_new,values_snapshot,values_append,values_sum,values_release";
static int64_t program[] = {
    ARM_HANDLE_HEADER(1, 5),
    ARM_I64, 2, ARM_I64, ARM_BOOL,
    ARM_OWNER, 0,
    ARM_OWNER, 1, ARM_BORROW,
    ARM_VOID, 2, ARM_BORROW, ARM_I64,
    ARM_I64, 1, ARM_BORROW,
    ARM_VOID, 1, ARM_OWNER,

    3, 1, ARM_CALL, 1, 0, ARM_BRANCH, 1, 1, 2, 2, 0, 2, 2, 2, 0,
       2, ARM_OWNER, ARM_I64, 7,
          ARM_CALL, 2, 1, 0,
          ARM_CALL, 3, 2, 0, 1,
          ARM_CALL, 4, 1, 0,
          ARM_CALL, 4, 1, 2,
          ARM_ADD, 4, 5,
          ARM_CALL, 5, 1, 2,
          ARM_CALL, 5, 1, 0,
          ARM_RETURN, 6,
       2, ARM_OWNER, ARM_I64, 3,
          ARM_CALL, 3, 2, 0, 1,
          ARM_CALL, 4, 1, 0,
          ARM_CALL, 5, 1, 0,
          ARM_RETURN, 3,
};
#else
// Both paths pass the same vector and element to the same generated
// update. Only the shared case keeps a second owner across this call.
static int64_t program[] = {
    ARM_HANDLE_HEADER(2, 7),
    ARM_OWNER, 2, ARM_OWNER, ARM_I32, // update
    ARM_I32, 2, ARM_I32, ARM_BOOL,    // trial
    ARM_BOOL, 1, ARM_BORROW,         // unique
    ARM_OWNER, 1, ARM_BORROW,        // copy
    ARM_VOID, 1, ARM_OWNER,          // release
    ARM_OWNER, 2, ARM_OWNER, ARM_I32, // append
    ARM_OWNER, 1, ARM_BORROW,        // retain
    ARM_I32, 1, ARM_BORROW,          // read
    ARM_OWNER, 0,                    // create

    3, 1, ARM_CALL, 2, 1, 0, ARM_BRANCH, 2, 2, 2, 0, 1, 1, 2, 0, 1,
       2, ARM_OWNER, ARM_I32, 2, ARM_CALL, 3, 1, 0, ARM_CALL, 4, 1, 0,
          ARM_JUMP, 2, 2, 2, 1,
       2, ARM_OWNER, ARM_I32, 1, ARM_CALL, 5, 2, 0, 1, ARM_RETURN, 2,

    4, 1, ARM_CALL, 8, 0, ARM_BRANCH, 1, 1, 2, 2, 0, 2, 2, 2, 0,
       2, ARM_OWNER, ARM_I32, 3, ARM_CALL, 6, 1, 0, ARM_CALL, 0, 2, 0, 1,
          ARM_CALL, 4, 1, 2, ARM_JUMP, 3, 1, 3,
       2, ARM_OWNER, ARM_I32, 1, ARM_CALL, 0, 2, 0, 1, ARM_JUMP, 3, 1, 2,
       1, ARM_OWNER, 2, ARM_CALL, 7, 1, 0, ARM_CALL, 4, 1, 0, ARM_RETURN, 1,
};

static const char names[] = "update,trial,vec_unique,vec_copy,vec_release,vec_append,"
                            "vec_retain,vec_read,vec_create";
#endif

int main(int argc, char **argv) {
    if (argc != 3 || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return 2;
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = atoi(argv[1]);
    uint64_t start = now();
    coil_handle h = armature_compile_typed_v1("x86_64", names, program,
        sizeof(program) / sizeof(*program), flags);
    uint64_t elapsed = now() - start;
    assert(h);
    int64_t size = armature_size_v1(h);
    if (size <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
        return 1;
    }
    void *object = malloc(size);
    assert(object && armature_copy_v1(h, object, size) == size);
    assert(coil_handle_release(h) && !coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    FILE *out = fopen(argv[2], "wb");
    assert(out && fwrite(object, 1, size, out) == (size_t)size);
    assert(!fclose(out));
    free(object);
    printf("{\"compiler_ns\":%" PRIu64 ",\"compiler_peak_kib\":%" PRIu64 "}\n",
           elapsed, peak_kib());
}
#else

// A fixed-capacity vector allows one append without growth. Allocations
// beyond the initial vector therefore measure copy-on-write directly.
enum { initial = 16, initial_sum = initial * (initial + 1) / 2 };
typedef struct {
    unsigned refs, length, values[initial + 1];
} Vector;

// During preflight, check both identity and payload before freeing either
// owner. Keep the reference comparison outside the timed workload.
static _Bool preflight = 1, keep_alias;
static Vector *source;

static struct counters {
    uint64_t retains, releases, copies, allocs, frees, checks, appends, reads;
} counts;

static Vector *allocate(void) {
    Vector *v = malloc(sizeof(*v));
    if (!v) abort();
    ++counts.allocs;
    v->refs = 1;
    v->length = initial;
    return v;
}

Vector *vec_create(void) {
    Vector *v = allocate();
    for (unsigned i = 0; i < initial; ++i) v->values[i] = i + 1;
    if (preflight) {
        assert(!source);
        source = v;
    }
    return v;
}

Vector *vec_retain(Vector *v) {
    assert(v->refs == 1);
    ++counts.retains;
    ++v->refs;
    return v;
}

_Bool vec_unique(Vector *v) {
    assert(v->refs);
    ++counts.checks;
    return v->refs == 1;
}

Vector *vec_copy(Vector *v) {
    assert(v->refs == 2 && v->length == initial);
    ++counts.copies;
    Vector *copy = allocate();
    memcpy(copy->values, v->values, initial * sizeof(unsigned));
    return copy;
}

Vector *vec_append(Vector *v, unsigned value) {
    assert(v->refs == 1 && v->length == initial);
    if (preflight) {
        assert(source && (v != source) == keep_alias);
        assert(source->refs == 1 && source->length == initial);
        for (unsigned i = 0; i < initial; ++i)
            assert(v->values[i] == i + 1 && source->values[i] == i + 1);
    }
    ++counts.appends;
    v->values[v->length++] = value;
    return v;
}

unsigned vec_read(Vector *v) {
    assert(v->refs == 1 && v->length == initial + 1);
    ++counts.reads;
    unsigned sum = 0;
    for (unsigned i = 0; i < v->length; ++i) sum += v->values[i];
    return sum;
}

void vec_release(Vector *v) {
    assert(v->refs);
    ++counts.releases;
    if (--v->refs == 0) {
        if (preflight && v == source) {
            assert(v->length == (keep_alias ? initial : initial + 1));
            for (unsigned i = 0; i < initial; ++i) assert(v->values[i] == i + 1);
            source = NULL;
        }
        ++counts.frees;
        free(v);
    }
}

extern unsigned trial(unsigned value, _Bool shared);

static void validate(uint64_t n, uint64_t shared) {
    assert(counts.retains == shared && counts.releases == n + 2 * shared);
    assert(counts.allocs == n + shared && counts.frees == counts.allocs);
    assert(counts.copies == shared && counts.checks == n);
    assert(counts.appends == n && counts.reads == n);
}

int main(int argc, char **argv) {
    if (argc != 3 || (strcmp(argv[1], "unique") && strcmp(argv[1], "shared"))) return 2;
    char *end;
    uint64_t n = strtoull(argv[2], &end, 10);
    if (*end || n == 0 || n > 1000000000) return 2;
    _Bool shared = !strcmp(argv[1], "shared");
    for (unsigned i = 0; i < 128; ++i) {
        unsigned value = 0x80000000u + i;
        keep_alias = i % 2;
        assert(trial(value, keep_alias) == initial_sum + value && !source);
        validate(i + 1, (i + 1) / 2);
    }
    preflight = 0;
    counts = (struct counters){0};
    uint64_t sum = 0;
    uint64_t start = now();
    for (unsigned i = 0; i < n; ++i) sum += trial(i, shared);
    uint64_t elapsed = now() - start;
    assert(sum == n * initial_sum + n * (n - 1) / 2);
    validate(n, shared ? n : 0);
    printf("{\"runtime_ns\":%" PRIu64 ",\"peak_rss_kib\":%" PRIu64
           ",\"sum\":%" PRIu64 ",\"retains\":%" PRIu64 ",\"releases\":%" PRIu64
           ",\"copies\":%" PRIu64 ",\"alloc_calls\":%" PRIu64
           ",\"requested_bytes\":%" PRIu64 ",\"free_calls\":%" PRIu64 "}\n",
           elapsed, peak_kib(), sum, counts.retains, counts.releases, counts.copies,
           counts.allocs, counts.allocs * sizeof(Vector), counts.frees);
}
#endif
