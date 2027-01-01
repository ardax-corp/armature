// Compatibility and malformed input for the typed C profile. Every released
// minor version must keep compiling, and no input may stop the host.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
// int64_t twice_plus(int64_t x, int64_t y) { return x + x + y; }
#define SIGNATURE ARM_I64, 2, ARM_I64, ARM_I64
#define BODY 1, 2, ARM_ADD, 0, 0, ARM_ADD, 2, 1, ARM_RETURN, 3
#define RELEASE ARM_VOID, 1, ARM_OWNER

static coil_runtime *runtime;

typedef struct {
    int minor, flags;
    const char *names, *why; // why an older minor must be refused
    int64_t words[32];
    int64_t size;
} Version;

#define WORDS(...) {__VA_ARGS__}, COUNT(((int64_t[]){__VA_ARGS__}))
#define PLAIN(minor, header, why) {minor, 0, "f", why, WORDS(header, SIGNATURE, BODY)}
#define MEMORY(minor, header, why) \
    {minor, ARM_ALLOW_MEMORY, "f", why, WORDS(header, SIGNATURE, BODY)}

// One entry per header in typed.h, in release order.
static const Version versions[] = {
    PLAIN(0, ARM_TYPED_HEADER(1), NULL),
    PLAIN(1, ARM_SCALAR_HEADER(1), "version 1.1 "),
    PLAIN(2, ARM_FFI_HEADER(1, 0), "version 1.2 "),
    PLAIN(3, ARM_PAIR_HEADER(1, 0), "version 1.3 "),
    PLAIN(4, ARM_PAIR_ARGS_HEADER(1, 0), "version 1.4 "),
    PLAIN(5, ARM_F32_PAIR_HEADER(1, 0), "version 1.5 "),
    MEMORY(6, ARM_MEMORY_HEADER(1, 0), "version 1.6 "),
    MEMORY(7, ARM_SLOT_HEADER(1, 0), "version 1.7 "),
    PLAIN(8, ARM_HANDLE_HEADER(1, 0), "version 1.8 "),
    PLAIN(9, ARM_TRY_HEADER(1, 0), "version 1.9 "),
    PLAIN(10, ARM_FAILURE_HEADER(1, 0), "version 1.10 "),
    PLAIN(11, ARM_CHECKED_HEADER(1, 0), "version 1.11"),
    PLAIN(12, ARM_POWER_HEADER(1, 0), "version 1.12 "),
    PLAIN(13, ARM_BOUNDS_HEADER(1, 0), "version 1.13 "),
    PLAIN(14, ARM_PROJECTION_HEADER(1, 0), "version 1.14 "),
    MEMORY(15, ARM_VECTOR_HEADER(1, 0), "version 1.15 "),
    PLAIN(16, ARM_I128_HEADER(1, 0), "version 1.16"),
    PLAIN(17, ARM_SAT128_HEADER(1, 0), "version 1.17 "),
    PLAIN(18, ARM_CHECKED_WIDTHS_HEADER(1, 0), "version 1.18 "),
    PLAIN(19, ARM_VECTOR_VALUES_HEADER(1, 0), "version 1.19"),
    MEMORY(20, ARM_MOVE_HEADER(1, 0), "version 1.20 "),
    PLAIN(21, ARM_SWITCH_HEADER(1, 0), "version 1.21"),
    {22, 2, "f,release", "version 1.22 ",
     WORDS(ARM_CLEANUP_HEADER(1, 1, 1), SIGNATURE, RELEASE, BODY)},
    PLAIN(23, ARM_MANAGED_PAIR_HEADER(1, 0), "version 1.23,"),
    PLAIN(24, ARM_PAIR_TRANSFER_HEADER(1, 0), "version 1.24 "),
    {25, 2, "f,release", "version 1.25 ",
     WORDS(ARM_GUARD_CLEANUP_HEADER(1, 1, 1), SIGNATURE, RELEASE, BODY)},
    PLAIN(26, ARM_SELECT_HEADER(1), "version 1.26"),
    PLAIN(27, ARM_VARIADIC_HEADER(1, 0), "version 1.27 "),
    PLAIN(28, ARM_GUARD_STATUS_HEADER(1, 0), "version 1.28,"),
    PLAIN(29, ARM_PROPAGATE_HEADER(1, 0), "version 1.29 "),
    PLAIN(30, ARM_LOCAL_PROJECTION_HEADER(1, 0), "version 1.30 "),
    PLAIN(31, ARM_MANAGED_VARIADIC_HEADER(1, 0), "version 1.31"),
    PLAIN(32, ARM_BORROW_PAIR_HEADER(1, 0), "version 1.32,"),
    PLAIN(33, ARM_BORROW_RESULT_HEADER(1, 0), "version 1.33,"),
    {34, ARM_ALLOW_MEMORY, "f,table", "version 1.34 ",
     WORDS(ARM_TABLE_HEADER(1, 1), 2, 7, 9, SIGNATURE, BODY)},
};

static coil_handle compile(const char *arch, const char *names, const int64_t *words, int64_t size,
                           int64_t flags) {
    // A heap copy of the exact size lets a memory checker see an overread.
    int64_t *copy = malloc((size_t)(size > 0 ? size : 1) * sizeof *copy);
    assert(copy);
    if (size > 0) memcpy(copy, words, (size_t)size * sizeof *copy);
    coil_handle h = armature_compile_typed_v1(arch, names, copy, size, flags);
    free(copy);
    if (!h || coil_runtime_panicked(runtime)) {
        const char *error = coil_last_error();
        fprintf(stderr, "compiler panicked: %s\n", error ? error : "(no message)");
        for (int64_t i = 0; i < size; ++i) fprintf(stderr, "%" PRId64 ", ", words[i]);
        fputc('\n', stderr);
        abort();
    }
    return h;
}

static void reject(const char *arch, const char *names, const int64_t *words, int64_t size,
                   int64_t flags, const char *why) {
    coil_handle h = compile(arch, names, words, size, flags);
    const char *error = armature_error_v1(h);
    if (armature_size_v1(h) || !error || !*error || !strstr(error, why)) {
        fprintf(stderr, "expected \"%s\", received %s\n", why, error ? error : "(null)");
        abort();
    }
    assert(coil_handle_release(h));
}

static void *object(const char *arch, const char *names, const int64_t *words, int64_t size,
                    int64_t flags, int64_t *bytes) {
    coil_handle h = compile(arch, names, words, size, flags);
    *bytes = armature_size_v1(h);
    if (*bytes <= 0) {
        fprintf(stderr, "%s version 1.%" PRId64 ": %s\n", arch, words[2], armature_error_v1(h));
        abort();
    }
    void *out = malloc((size_t)*bytes);
    assert(out && armature_copy_v1(h, out, *bytes) == *bytes);
    assert(coil_handle_release(h));
    return out;
}

static void older_and_newer(const char *arch) {
    int64_t n, m;
    void *first = object(arch, "f", versions[0].words, versions[0].size, 1, &n);
    for (int i = 0; i < COUNT(versions); ++i) {
        Version v = versions[i];
        assert(v.minor == i && v.words[2] == i);
        void *current = object(arch, v.names, v.words, v.size, v.flags | 1, &m);
        // The same function under any header is the same object, unless the
        // profile itself adds unwind rows or a table.
        if (!(v.flags & 2) && !strchr(v.names, ',')) assert(m == n && !memcmp(first, current, n));
        // A producer may be newer than the library if it needs nothing new.
        v.words[2] = 1000;
        int64_t k;
        void *newer = object(arch, v.names, v.words, v.size, v.flags | 1, &k);
        assert(k == m && !memcmp(current, newer, m));
        free(newer);
        free(current);
        if (i) {
            v.words[2] = i - 1;
            reject(arch, v.names, v.words, v.size, v.flags | 1, v.why);
        }
    }
    free(first);
}

static void headers(void) {
    Version v = versions[2];
    static const struct { int at; int64_t value; const char *why; } cases[] = {
        {0, 0, "expected ARMT"}, {0, 0x544d5241, "expected ARMT"}, {0, INT64_MIN, "expected ARMT"},
        {1, 0, "version 1.x, received 0.2"}, {1, 2, "version 1.x, received 2.2"},
        {1, -1, "version 1.x"}, {2, -1, "version 1.x, received 1.-1"},
        {2, INT64_MIN, "version 1.x"}, {3, 3 | 1LL << 33, "unsupported required feature"},
        {3, 3 | 1LL << 62, "unsupported required feature"}, {3, -1, "unsupported required feature"},
        {4, 1, "standalone runtime 0"}, {5, 0, "function count"}, {5, 2, "function count"},
        {5, -1, "invalid count"}, {5, INT64_MAX, "invalid count"}, {6, 1, "function count"},
        {6, INT64_MIN, "invalid count"},
    };
    for (int i = 0; i < COUNT(cases); ++i) {
        int64_t words[32];
        memcpy(words, v.words, sizeof words);
        words[cases[i].at] = cases[i].value;
        reject("x86_64", "f", words, v.size, 1, cases[i].why);
    }
    reject("x86_64", "f", v.words, 0, 1, "nonempty");
    reject("x86_64", "f", v.words, -1, 1, "nonempty");
    reject("x86_64", "", v.words, v.size, 1, "empty or duplicate");
    reject("x86_64", "f,f", v.words, v.size, 1, "function count");
    reject("x86_64", "f", v.words, v.size, 8, "flags");
    reject("x86_64", "f", v.words, v.size, 1LL << 24, "flags");
    reject("none", "f", v.words, v.size, 1, "architecture");
    coil_handle h = armature_compile_typed_v1("x86_64", "f", NULL, 4, 1);
    assert(h && !armature_size_v1(h) && strstr(armature_error_v1(h), "nonempty"));
    assert(coil_handle_release(h));
}

// A loop, a call, a switch, a pair, storage, a check and ownership, so that
// changed words reach most of the reader.
static const int64_t control[] = {
    ARM_SWITCH_HEADER(2, 1),
    ARM_I64, 2, ARM_I64, ARM_I64, ARM_I32, 1, ARM_F64, ARM_I64, 1, ARM_I64,
    4, 0, ARM_JUMP, 1, 2, 0, 1,
    2, ARM_I64, ARM_I64, 3, ARM_CONST, ARM_I64, 1, ARM_SUB, 0, 2, ARM_CALL, 2, 1, 1,
    ARM_SWITCH, 3, 2, 3, 1, 4, 0, 2, 1, 4, 7, 1, 2, 3, 4,
    1, ARM_I64, 0, ARM_RETURN, 0,
    1, ARM_I64, 0, ARM_TRAP, 0, 0,
    1, 1, ARM_SAT_I32, 0, ARM_RETURN, 1,
};
static const int64_t storage[] = {
    ARM_SLOT_HEADER(1, 0),
    ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_PAIR(ARM_F32, ARM_I32), ARM_I64,
    1, 8, ARM_SLOT, 16, 8, ARM_STORE, 2, 8, 1, ARM_LOAD, ARM_I64, 2, 8, ARM_FIELD, 0, 0,
    ARM_PROMOTE, 5, ARM_STORE, 2, 0, 6, ARM_LOAD, ARM_F64, 2, 0, ARM_MAKE_PAIR, 4, 8, ARM_RETURN, 9,
};
static const int64_t guarded[] = {
    ARM_GUARD_CLEANUP_HEADER(1, 2, 2),
    ARM_I64, 3, ARM_I64, ARM_I64, ARM_OWNER, ARM_I64, 2, ARM_I64, ARM_I64, RELEASE,
    1, 2, ARM_CHECKED, ARM_MUL, 0, 1, 42, 1, ARM_CALL, 2, 1, 2, ARM_RETURN, 3,
};
static const int64_t kernel[] = {
    ARM_VECTOR_VALUES_HEADER(1, 0),
    ARM_I128, 3, ARM_I64, ARM_I64, ARM_I128,
    1, 5, ARM_JOIN128, 0, 1, ARM_REINTERPRET, ARM_VI32X4, 3, ARM_REINTERPRET, ARM_VI32X4, 2,
    ARM_MAP, ARM_I32X4, 2, 4, 5, 1, ARM_ADD, 0, 1, 2, ARM_REINTERPRET, ARM_I128, 6, ARM_RETURN, 7,
};

static const int64_t calls[] = {
    ARM_PROPAGATE_HEADER(1, 2),
    ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64,
    ARM_PAIR(ARM_I64, ARM_I64), 1, ARM_I64, ARM_I64, 1, ARM_I64,
    1, 9, ARM_CALL, 1, 1, 0, ARM_FIELD, 2, 0, ARM_FIELD, 2, 1, ARM_PROPAGATE, 3, 4,
    ARM_CHECKED, ARM_SDIV, 5, 1, 9, ARM_GUARD_STATUS, ARM_INDIRECT, 0, 2, 1, 6,
    ARM_CONST, ARM_I64, 0, ARM_CALL, 2, 1, 7, ARM_MAKE_PAIR, 9, 8, ARM_RETURN, 10,
};
static const int64_t owners[] = {
    ARM_PAIR_TRANSFER_HEADER(1, 2),
    ARM_PAIR(ARM_OWNER, ARM_I64), 2, ARM_PAIR(ARM_I64, ARM_OWNER), ARM_I64,
    ARM_PAIR(ARM_OWNER, ARM_OWNER), 1, ARM_OWNER, RELEASE,
    1, 10, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_CALL, 1, 1, 3, ARM_FIELD, 4, 0, ARM_FIELD, 4, 1,
    ARM_CALL, 2, 1, 6, ARM_ADD, 2, 1, ARM_CONST, ARM_I64, 5, ARM_ADD, 8, 9,
    ARM_MAKE_PAIR, 5, 10, ARM_RETURN, 11,
};
static const int64_t variadic[] = {
    ARM_VARIADIC_HEADER(1, 1),
    ARM_I32, 2, ARM_I64, ARM_F64, ARM_I32, 1, ARM_I64,
    1, 1, ARM_VARIADIC, -1, 1, 3, 0, 1, 0, ARM_RETURN, 2,
};
static const int64_t tables[] = {
    ARM_TABLE_HEADER(1, 2), 2, 7, 9, 1, 3, ARM_I64, 1, ARM_I64,
    1, 4, ARM_TABLE, 1, ARM_LOAD, ARM_I64, 1, 0, ARM_LOAD, ARM_I64, 1, 0, ARM_ADD, 2, 3, ARM_RETURN, 4,
};

static const struct {
    const char *label, *names;
    const int64_t *words;
    int64_t size, flags;
} streams[] = {
    {"control", "loop,narrow,next", control, COUNT(control), 1},
    {"storage", "swap", storage, COUNT(storage), 1 | ARM_ALLOW_MEMORY},
    {"guarded", "scale,report,release", guarded, COUNT(guarded), 3},
    {"kernel", "mix", kernel, COUNT(kernel), 1},
    {"calls", "divide,start,finish", calls, COUNT(calls), 3},
    {"owners", "split,share,drop", owners, COUNT(owners), 1},
    {"variadic", "print,print_impl", variadic, COUNT(variadic), 1},
    {"tables", "lookup,low,high", tables, COUNT(tables), 1 | ARM_ALLOW_MEMORY},
};

// A fixed sequence, so that a failure repeats on every host.
static uint64_t next_random(uint64_t *state) {
    *state ^= *state << 13;
    *state ^= *state >> 7;
    *state ^= *state << 17;
    return *state;
}

static int one_result(const char *arch, int i, const int64_t *words, int64_t size) {
    coil_handle h = compile(arch, streams[i].names, words, size, streams[i].flags);
    const char *error = armature_error_v1(h);
    int ok = armature_size_v1(h) > 0;
    // An object has no diagnostic. A diagnostic has no object.
    assert(ok == !(error && *error));
    assert(coil_handle_release(h));
    return ok;
}

static void malformed(const char *arch, int trials) {
    static const int64_t values[] = {
        0, 1, 2, 7, 8, 17, 99, 255, -1, -2, 1LL << 31, 1LL << 32, 1LL << 61, INT64_MAX, INT64_MIN,
    };
    for (int i = 0; i < COUNT(streams); ++i) {
        int64_t size = streams[i].size, n, accepted = 0, rejected = 0;
        free(object(arch, streams[i].names, streams[i].words, size, streams[i].flags, &n));
        for (int64_t at = 1; at < size; ++at)
            reject(arch, streams[i].names, streams[i].words, at, streams[i].flags, "");
        int64_t *words = malloc((size_t)(size + 1) * sizeof *words);
        assert(words);
        memcpy(words, streams[i].words, (size_t)size * sizeof *words);
        words[size] = 0;
        reject(arch, streams[i].names, words, size + 1, streams[i].flags, "trailing");
        // Any single changed word gives an object or a diagnostic.
        for (int64_t at = 0; at < size; ++at) {
            int64_t saved = words[at];
            for (int v = 0; v < COUNT(values) + 2; ++v) {
                words[at] = v < COUNT(values) ? values[v] : v == COUNT(values) ? saved - 1 : saved + 1;
                if (one_result(arch, i, words, size)) accepted += 1;
                else rejected += 1;
            }
            words[at] = saved;
        }
        // Then several changes at once. Reusing words of the same stream
        // keeps more inputs plausible than random numbers would.
        uint64_t state = 0x9e3779b97f4a7c15u + (uint64_t)i;
        for (int trial = 0; trial < trials; ++trial) {
            memcpy(words, streams[i].words, (size_t)size * sizeof *words);
            for (int changes = 2 + (int)(next_random(&state) % 3); changes > 0; --changes) {
                int64_t at = 7 + (int64_t)(next_random(&state) % (uint64_t)(size - 7));
                int64_t from = (int64_t)(next_random(&state) % (uint64_t)size);
                words[at] = next_random(&state) % 4 ? streams[i].words[from]
                                                    : (int64_t)(next_random(&state) % 128);
            }
            if (one_result(arch, i, words, size)) accepted += 1;
            else rejected += 1;
        }
        free(words);
        // The runtime is still usable after every rejected input.
        free(object(arch, streams[i].names, streams[i].words, size, streams[i].flags, &n));
        printf("%s %s: %" PRId64 " changed words accepted, %" PRId64 " rejected\n",
               arch, streams[i].label, accepted, rejected);
    }
}

int main(int argc, char **argv) {
    assert(argc == 2 || argc == 3);
    int trials = argc == 3 ? atoi(argv[2]) : 2000;
    runtime = coil_runtime_new();
    assert(runtime);
    older_and_newer(argv[1]);
    headers();
    malformed(argv[1], trials);
    coil_stats stats;
    coil_runtime_stats(runtime, &stats);
    assert(stats.handles == 0);
    coil_runtime_free(runtime);
    return 0;
}
