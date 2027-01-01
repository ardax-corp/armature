// Compile a typed group with one fixed prefix shared by multiple tail shapes.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
#define WRAPPER ARM_I64, 6, ARM_I64, ARM_F32, ARM_BOOL, ARM_I32, ARM_I64, ARM_F64
#define RECORD 6, 7, 4, 5, 3
// Four records exhaust both register banks. The I64 remains live across
// the call and the indirect target is never one of the outgoing arguments.
#define PROBE(ptr) 1, 4, ARM_PROMOTE, 1, ARM_BOOL_I32, 2, \
    ARM_VARIADIC, ptr, 4, 23, 1, 2, 3, RECORD, RECORD, RECORD, RECORD, \
    ARM_XOR, 8, 4, ARM_RETURN, 9

static const char names[] = "var_direct,var_indirect,var_empty,var_word,var_probe,var_count";
static int64_t group[] = {
    ARM_VARIADIC_HEADER(4, 2),
    WRAPPER, WRAPPER,
    ARM_I64, 1, ARM_I32,
    ARM_I64, 2, ARM_I32, ARM_I64,
    ARM_I64, 3, ARM_F32, ARM_BOOL, ARM_I32,
    ARM_I64, 1, ARM_I32,
    PROBE(-1), PROBE(0),
    1, 1, ARM_VARIADIC, -1, 5, 1, 0, ARM_RETURN, 1,
    1, 1, ARM_VARIADIC, -1, 5, 2, 0, 1, ARM_RETURN, 2,
};
static const char locations[] =
    "0\t44\t11\t1\tvarargs.coil\n"
    "1\t82\t41\t1\tvarargs.coil\n"
    "2\t116\t21\t1\tvarargs.coil\n"
    "3\t125\t31\t1\tvarargs.coil\n";

static void reject(int64_t *words, int64_t n, const char *expected) {
    coil_handle h = armature_compile_typed_v1("x86_64", "test,probe", words, n, 0);
    assert(h);
    const char *error = armature_error_v1(h);
    if (armature_size_v1(h) != 0 || !error || !strstr(error, expected)) {
        fprintf(stderr, "expected '%s', got '%s'\n", expected, error ? error : "");
        abort();
    }
    assert(coil_handle_release(h));
}

struct mutation { int index; int64_t value; const char *message; };

static void reject_mutations(int64_t *words, int64_t n, const struct mutation *cases, int64_t count) {
    for (int64_t i = 0; i < count; ++i) {
        int index = cases[i].index;
        int64_t original = words[index];
        words[index] = cases[i].value;
        reject(words, n, cases[i].message);
        words[index] = original;
    }
}

static void invalid_managed(void) {
    // All operands lower to I64. Width checks alone cannot distinguish a
    // borrowed handle from the pointer or either scalar argument.
    int64_t words[] = {
        ARM_MANAGED_VARIADIC_HEADER(1, 1),
        ARM_I64, 2, ARM_I64, ARM_BORROW,
        ARM_I64, 1, ARM_I64,
        1, 1, ARM_VARIADIC, -1, 1, 2, 0, 0, ARM_RETURN, 2,
    };
    assert(words[16] == ARM_VARIADIC && words[10] == ARM_BORROW);
    const struct mutation cases[] = {
        {2, 30, "ARM_FEATURE_HANDLES"},
        {17, 1, "variadic"},          // indirect target
        {20, 1, "variadic"},          // fixed operand
        {21, 1, "variadic"},          // unnamed operand
        {13, ARM_BORROW, "variadic"}, // declared fixed parameter
        {11, ARM_OWNER, "variadic"},  // declared result
        {10, ARM_OWNER, "unreleased owner"},
    };
    reject_mutations(words, COUNT(words), cases, COUNT(cases));
    // A matching role on both sides must not bypass the scalar-only rule.
    words[13] = ARM_BORROW;
    words[20] = 1;
    reject(words, COUNT(words), "variadic");
}

static void invalid(void) {
    invalid_managed();
    int64_t sample[] = {
        ARM_VARIADIC_HEADER(1, 1),
        ARM_I64, 4, ARM_I64, ARM_I32, ARM_BOOL, ARM_F32,
        ARM_I64, 1, ARM_I32,
        1, 1, ARM_VARIADIC, -1, 1, 2, 1, 0, ARM_RETURN, 4,
    };
    assert(sample[18] == ARM_VARIADIC);
    const struct mutation cases[] = {
        {2, 26, "typed version 1.27"},
        {3, sample[3] & ~ARM_FEATURE_FFI, "typed version 1.27"},
        {3, sample[3] & ~ARM_FEATURE_VARIADIC, "ARM_FEATURE_VARIADIC"},
        {3, sample[3] | ARM_FEATURE_HANDLES, "ARM_FEATURE_HANDLES"},
        {19, -2, "variadic pointer"}, {19, 1, "variadic pointer"},
        {19, 4, "variadic pointer"},
        {20, 0, "variadic import"}, {20, 2, "variadic import"},
        {21, -1, "invalid count"}, {21, INT64_MAX, "invalid count"},
        {21, 0, "fixed argument"}, {22, 0, "fixed argument"},
        {23, 4, "variadic argument"}, {23, -1, "variadic argument"},
        {23, 2, "promote variadic"}, {23, 3, "promote variadic"},
    };
    reject_mutations(sample, COUNT(sample), cases, COUNT(cases));
    reject(sample, 21, "truncated");
    reject(sample, 23, "invalid count");
    sample[3] |= ARM_FEATURE_I128;
    sample[9] = ARM_I128;
    reject(sample, COUNT(sample), "variadic calls require scalar arguments");
    sample[9] = ARM_I64;
    sample[13] = ARM_I128;
    reject(sample, COUNT(sample), "variadic calls require a scalar or void result");
    int64_t mixed[] = {
        ARM_VARIADIC_HEADER(1, 1),
        ARM_I64, 1, ARM_I32, ARM_I64, 1, ARM_I32,
        1, 2, ARM_CALL, 1, 1, 0, ARM_VARIADIC, -1, 1, 1, 0, ARM_RETURN, 2,
    };
    reject(mixed, COUNT(mixed), "ordinary and variadic");
    int64_t pair[] = {
        ARM_VARIADIC_HEADER(1, 1),
        ARM_I64, 2, ARM_I32, ARM_I64, ARM_I64, 1, ARM_I32,
        1, 2, ARM_MAKE_PAIR, 1, 1, ARM_VARIADIC, -1, 1, 2, 0, 2, ARM_RETURN, 3,
    };
    pair[3] |= ARM_FEATURE_PAIRS;
    reject(pair, COUNT(pair), "variadic calls require");
}

int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    assert(group[44] == ARM_VARIADIC && group[82] == ARM_VARIADIC);
    assert(group[116] == ARM_VARIADIC && group[125] == ARM_VARIADIC);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    int64_t flags = atoi(argv[2]);
    if (!flags && !strcmp(argv[1], "x86_64")) invalid();
    if (argc == 4) flags |= ARM_TYPED_JOBS(atoi(argv[3]));
    coil_handle h = flags
        ? armature_compile_typed_debug_v1(argv[1], names, group, COUNT(group), flags, locations)
        : armature_compile_typed_v1(argv[1], names, group, COUNT(group), flags);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s: %s\n", argv[1], armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h) && !coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}
