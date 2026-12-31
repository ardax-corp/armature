// Host-side producer for typed recoverable guards. The success path builds
// its own (value, 0) pair. Every failure pair is produced by the backend.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
#define PAIR ARM_PAIR(ARM_I64, ARM_I64)
#define BINARY PAIR, 2, ARM_I64, ARM_I64
#define TERNARY PAIR, 3, ARM_I64, ARM_I64, ARM_I64
#define CHECK(op, x, y, site) ARM_CHECKED, op, x, y, site, ARM_GUARD_STATUS
#define SUCCESS(value, zero) ARM_CONST, ARM_I64, 0, ARM_MAKE_PAIR, value, zero, ARM_RETURN, (zero) + 1
#define BODY(op, site) 1, 3, CHECK(op, 0, 1, site), SUCCESS(2, 3)

static const char names[] =
    "status_add,status_sub,status_mul,status_div,status_rem,status_left,status_right,"
    "status_power,status_index,status_chain,status_mixed,status_unused,status_i32,"
    "status_i128,status_forward,status_relay,status_repeat,status_discard,status_report";
static int64_t group[] = {
    ARM_PROPAGATE_HEADER(18, 1),
    BINARY, BINARY, BINARY, BINARY, BINARY, BINARY, BINARY, BINARY, BINARY,
    TERNARY, TERNARY, BINARY, PAIR, 2, ARM_I32, ARM_I32, BINARY,
    BINARY, TERNARY, TERNARY, BINARY,
    ARM_I64, 2, ARM_I64, ARM_I64,
    BODY(ARM_ADD, INT64_MAX), BODY(ARM_SUB, INT64_MIN), BODY(ARM_MUL, 0),
    BODY(ARM_SDIV, -1), BODY(ARM_SREM, 0x100000001LL),
    BODY(ARM_SHL, 106), BODY(ARM_ASHR, 107),
    BODY(ARM_IPOW, 108), BODY(ARM_BOUNDS, 109),
    // The first failure wins, including when later operations would also fail.
    1, 5, CHECK(ARM_ADD, 0, 1, 201), CHECK(ARM_MUL, 3, 2, 202),
          CHECK(ARM_SDIV, 4, 1, 203), SUCCESS(5, 6),
    // These checks have the same reason but three different continuations.
    // Neither the trap nor the reporter may intercept site 303.
    1, 5, ARM_CHECKED, ARM_ADD, 0, 1, 301, 18,
          ARM_CHECKED, ARM_ADD, 3, 2, 302, -1,
          CHECK(ARM_ADD, 4, 1, 303), SUCCESS(5, 6),
    1, 3, CHECK(ARM_MUL, 0, 1, 401), SUCCESS(0, 3),
    1, 4, CHECK(ARM_ADD, 0, 1, 501), ARM_SEXT, 2, SUCCESS(3, 4),
    // Treat (lo, hi) as one signed integer and return its incremented high word.
    1, 6, ARM_JOIN128, 0, 1, ARM_WIDE_CONST, 1, 0, CHECK(ARM_ADD, 2, 3, 502),
          ARM_WORD128, 4, 1, SUCCESS(5, 6),
    // Arbitrary dynamic reasons, including nonzero high bits alone.
    1, 3, ARM_PROPAGATE, 0, 1, SUCCESS(2, 3),
    // Check the division status before multiplying its result.
    1, 7, ARM_CALL, 3, 2, 0, 1, ARM_FIELD, 3, 0, ARM_FIELD, 3, 1,
          ARM_PROPAGATE, 4, 5, CHECK(ARM_MUL, 6, 2, 601), SUCCESS(7, 8),
    // Forward twice, with the original low word live across both splits.
    1, 5, ARM_PROPAGATE, 0, 1, ARM_PROPAGATE, 3, 2,
          ARM_XOR, 4, 0, SUCCESS(5, 6),
    // Ignoring the successful result must not eliminate the failure edge.
    1, 3, ARM_PROPAGATE, 0, 1, SUCCESS(1, 3),
};

static void reject(int64_t *words, int64_t count, const char *expected) {
    coil_handle h = armature_compile_typed_v1("x86_64", "status", words, count, 0);
    assert(h);
    const char *message = armature_error_v1(h);
    if (armature_size_v1(h) || !message || !strstr(message, expected)) {
        fprintf(stderr, "expected '%s', received '%s'\n", expected, message ? message : "");
        abort();
    }
    assert(coil_handle_release(h));
}

static void invalid(void) {
    int64_t words[] = {ARM_GUARD_STATUS_HEADER(1, 0), BINARY, BODY(ARM_ADD, 17)};
    const int64_t features = words[3];
    assert(words[15] == ARM_CHECKED && words[20] == ARM_GUARD_STATUS);
    words[2] = 27;
    reject(words, COUNT(words), "typed version 1.28");
    words[2] = 28;
    words[3] = features & ~ARM_FEATURE_PAIRS;
    reject(words, COUNT(words), "typed version 1.28");
    words[3] = features & ~ARM_FEATURE_CHECKED;
    reject(words, COUNT(words), "typed version 1.28");
    words[3] = features | ARM_FEATURE_HANDLES;
    reject(words, COUNT(words), "ARM_FEATURE_HANDLES");
    words[3] = features & ~ARM_FEATURE_GUARD_STATUS;
    reject(words, COUNT(words), "ARM_FEATURE_GUARD_STATUS");
    words[3] = features;
    reject(words, 20, "truncated");
    words[20] = -3;
    reject(words, COUNT(words), "reporter");
    int64_t scalar[] = {
        ARM_GUARD_STATUS_HEADER(1, 0), ARM_I64, 2, ARM_I64, ARM_I64,
        1, 1, CHECK(ARM_MUL, 0, 1, 18), ARM_RETURN, 2,
    };
    reject(scalar, COUNT(scalar), "I64 pair result");
    int64_t mixed[] = {
        ARM_GUARD_STATUS_HEADER(1, 0), ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_I64, ARM_I64,
        1, 3, CHECK(ARM_ADD, 0, 1, 19), ARM_CONST, ARM_F64, 0,
              ARM_MAKE_PAIR, 2, 3, ARM_RETURN, 4,
    };
    reject(mixed, COUNT(mixed), "I64 pair result");

    int64_t forward[] = {
        ARM_PROPAGATE_HEADER(1, 0), BINARY,
        1, 3, ARM_PROPAGATE, 0, 1, SUCCESS(2, 3),
    };
    assert(forward[15] == ARM_PROPAGATE);
    forward[2] = 28;
    reject(forward, COUNT(forward), "typed version 1.29");
    forward[2] = 29;
    forward[3] &= ~ARM_FEATURE_GUARD_STATUS;
    reject(forward, COUNT(forward), "ARM_FEATURE_GUARD_STATUS");
    forward[3] = features;
    reject(forward, COUNT(forward), "ARM_FEATURE_PROPAGATE");
    forward[3] |= ARM_FEATURE_PROPAGATE;
    forward[14] = 1; // Permit the count check to reach the missing reason.
    reject(forward, 17, "truncated");
    forward[14] = 3;
    for (int i = 0; i < 2; ++i) {
        forward[16 + i] = i ? 2 : -1;
        reject(forward, COUNT(forward), "two I64 operands");
        forward[16 + i] = i;
        forward[11 + i] = ARM_I32;
        reject(forward, COUNT(forward), "two I64 operands");
        forward[11 + i] = ARM_I64;
    }
    forward[9] = ARM_F64;
    reject(forward, COUNT(forward), "I64 pair result");
}

int main(int argc, char **argv) {
    assert(argc == 3);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int flags = atoi(argv[2]);
    if (!flags && !strcmp(argv[1], "x86_64")) invalid();
    group[3] |= ARM_FEATURE_BOUNDS | ARM_FEATURE_POWER | ARM_FEATURE_CHECKED_WIDTHS |
                ARM_FEATURE_I128;
    coil_handle h = armature_compile_typed_v1(argv[1], names, group, COUNT(group), flags);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s: %s\n", argv[1], armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h));
    // Worker scheduling and a warm cache must preserve the failure mode and site.
    coil_handle cache = armature_cache_new_v1(1024 * 1024);
    void *other = malloc(n);
    assert(cache && other);
    for (int jobs = 1; jobs <= 2; ++jobs) {
        h = armature_compile_typed_cached_v1(cache, argv[1], names, group, COUNT(group),
                                             flags | ARM_TYPED_JOBS(jobs));
        assert(h && armature_size_v1(h) == n);
        assert(armature_copy_v1(h, other, n) == n && !memcmp(bytes, other, n));
        assert(coil_handle_release(h));
    }
    assert(armature_cache_hits_v1(cache) == group[5] && coil_handle_release(cache));
    free(other);
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}
