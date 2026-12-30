// Produce a typed group directly from a C host, independent of Coil archives.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
static const char names[] =
    "typed_choose,typed_single,typed_wide,typed_checked,typed_loop,"
    "typed_product,typed_less,typed_equal,typed_ratio,typed_flt,typed_feq";
static int64_t group[] = {
    ARM_TYPED_HEADER(11),
    ARM_F32, 3, ARM_BOOL, ARM_F32, ARM_F32,
    ARM_F32, 2, ARM_F32, ARM_F32,
    ARM_F32, 2, ARM_F32, ARM_F32,
    ARM_I64, 2, ARM_BOOL, ARM_I64,
    ARM_F32, 2, ARM_I32, ARM_F32,
    ARM_I32, 2, ARM_I32, ARM_I32,
    ARM_I32, 2, ARM_I64, ARM_I64,
    ARM_I32, 2, ARM_BOOL, ARM_BOOL,
    ARM_F64, 2, ARM_F64, ARM_F64,
    ARM_BOOL, 2, ARM_F32, ARM_F32,
    ARM_BOOL, 2, ARM_F64, ARM_F64,

    // The branch selects a forward call. Each edge carries the exact types.
    4,
        0, ARM_BRANCH, 0, 1, 2, 1, 2, 2, 2, 1, 2,
        2, ARM_F32, ARM_F32, 1, ARM_CALL, 1, 2, 0, 1, ARM_JUMP, 3, 1, 2,
        2, ARM_F32, ARM_F32, 1, ARM_CALL, 2, 2, 0, 1, ARM_JUMP, 3, 1, 2,
        1, ARM_F32, 0, ARM_RETURN, 0,
    // (a + b) - a at two different precisions.
    1, 2, ARM_FADD, 0, 1, ARM_FSUB, 2, 0, ARM_RETURN, 3,
    1, 5, ARM_PROMOTE, 0, ARM_PROMOTE, 1, ARM_FADD, 2, 3,
          ARM_FSUB, 4, 2, ARM_DEMOTE, 5, ARM_RETURN, 6,
    // An explicit guard. Only the false edge traps.
    3,
        0, ARM_BRANCH, 0, 1, 1, 1, 2, 0,
        1, ARM_I64, 2, ARM_CONST, ARM_I64, 1, ARM_ADD, 0, 1, ARM_RETURN, 2,
        0, 3, ARM_CONST, ARM_I64, 7, ARM_CONST, ARM_I64, 42,
            ARM_CALL, 6, 2, 0, 1, ARM_TRAP, 0, 1,
    // Carry a counter, increment and accumulator around a backedge.
    4,
        1, ARM_CONST, ARM_F32, 0x3f800000, ARM_JUMP, 1, 3, 0, 1, 2,
        3, ARM_I32, ARM_F32, ARM_F32, 0,
            ARM_BRANCH, 0, 2, 3, 0, 1, 2, 3, 1, 2,
        3, ARM_I32, ARM_F32, ARM_F32, 3,
            ARM_CONST, ARM_I32, 1, ARM_SUB, 0, 3, ARM_FADD, 1, 2,
            ARM_JUMP, 1, 3, 4, 1, 5,
        1, ARM_F32, 0, ARM_RETURN, 0,
    1, 1, ARM_MUL, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_SLT, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_EQ, 0, 1, ARM_RETURN, 2,
    1, 3, ARM_CONST, ARM_F64, INT64_C(0x4000000000000000),
          ARM_FMUL, 0, 2, ARM_FDIV, 3, 1, ARM_RETURN, 4,
    1, 1, ARM_FLT, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_FEQ, 0, 1, ARM_RETURN, 2,
};

static void reject(const char *symbols, int64_t *data, int64_t size, const char *why) {
    coil_handle h = armature_compile_typed_v1("x86_64", symbols, data, size, 1);
    assert(h && !armature_size_v1(h));
    const char *error = armature_error_v1(h);
    if (!error || !*error || !strstr(error, why)) {
        fprintf(stderr, "expected %s, received %s\n", why, error ? error : "(null)");
        abort();
    }
    assert(coil_handle_release(h));
}

static void invalid(coil_runtime *runtime) {
    reject("x", NULL, 1, "nonempty");
    reject("x", group, COUNT(group), "function count");
    reject("a,a,b,c,d,e,f,g,h,i,j", group, COUNT(group), "duplicate");
    int64_t tiny[] = {ARM_TYPED_HEADER(1), ARM_F32, 1, ARM_F32, 1, 0, ARM_RETURN, 0};
    for (int64_t i = 0; i < COUNT(tiny); ++i) reject("x", tiny, i, "");
    tiny[1] = 2;
    reject("x", tiny, COUNT(tiny), "version 1.x");
    tiny[1] = 1;
    tiny[3] = 128;
    reject("x", tiny, COUNT(tiny), "feature bits");
    tiny[3] = 0;
    tiny[4] = 35;
    reject("x", tiny, COUNT(tiny), "runtime 0");
    tiny[4] = 0;
    tiny[8] = 99;
    reject("x", tiny, COUNT(tiny), "scalar type");
    tiny[8] = ARM_F64;
    reject("x", tiny, COUNT(tiny), "return");
    int64_t bad[] = {ARM_TYPED_HEADER(1), ARM_F32, 2, ARM_F32, ARM_F64, 1, 1,
                     ARM_FADD, 0, 1, ARM_RETURN, 2};
    reject("mix", bad, COUNT(bad), "mix block 0 value 2");
    bad[12] = ARM_CALL;
    bad[13] = 0;
    bad[14] = 2;
    bad[15] = 1;
    bad[16] = 0;
    reject("mix", bad, COUNT(bad), "invalid argument 0");
    reject(names, group, COUNT(group) - 1, "truncated");
    // A forward edge is checked after the destination is known. Its
    // diagnostic must still name the source block.
    int64_t edge[] = {ARM_TYPED_HEADER(1), ARM_F32, 1, ARM_F32, 2,
                      0, ARM_JUMP, 1, 1, 0,
                      1, ARM_I32, 1, ARM_CONST, ARM_F32, 0, ARM_RETURN, 1};
    reject("forward", edge, COUNT(edge), "forward block 0: wrong type at edge to block 1 argument 0");
    edge[12] = 2;
    reject("forward", edge, COUNT(edge), "unknown target block 2");
    edge[12] = 1;
    edge[14] = -1;
    reject("forward", edge, COUNT(edge), "unknown terminator value -1");
    int64_t extra[] = {ARM_TYPED_HEADER(1), ARM_BOOL, 0, 1,
                       1, ARM_CONST, ARM_BOOL, 1, ARM_RETURN, 0, 77};
    reject("flag", extra, COUNT(extra), "trailing");
    extra[12] = 3;
    reject("flag", extra, COUNT(extra) - 1, "invalid operand");
    extra[10] = 999;
    reject("flag", extra, COUNT(extra) - 1, "unknown instruction 999");
    const char *invalid_maps[] = {"", "11\t-1\t1\t1\tx", "0\t0\t1\t1\tx", "broken"};
    for (int i = 0; i < COUNT(invalid_maps); ++i) {
        coil_handle h = armature_compile_typed_debug_v1("x86_64", names, group, COUNT(group),
                                                       1, invalid_maps[i]);
        assert(h && !armature_size_v1(h) && *armature_error_v1(h));
        assert(coil_handle_release(h));
    }
    // Only the discarded edge has a source location.
    int64_t dead[] = {ARM_TYPED_HEADER(1), ARM_I64, 0, 3,
                      1, ARM_CONST, ARM_BOOL, 1, ARM_BRANCH, 0, 1, 0, 2, 0,
                      0, 1, ARM_CONST, ARM_I64, 0, ARM_RETURN, 0,
                      0, 1, ARM_CONST, ARM_I64, 42, ARM_TRAP, 0, 0};
    for (int opt = 0; opt <= 1; ++opt) {
        coil_handle h = armature_compile_typed_debug_v1("x86_64", "dead", dead, COUNT(dead),
                                                       opt, "0\t31\t1\t1\tdead.coil");
        assert(h);
        if (opt) {
            assert(!armature_size_v1(h) && strstr(armature_error_v1(h), "no recorded source"));
        } else {
            assert(armature_size_v1(h) > 0);
        }
        assert(coil_handle_release(h));
    }
    // Exercise both successful and rejected requests on one runtime.
    coil_stats warm, after;
    for (int i = 0; i < 12; ++i) {
        coil_handle h = armature_compile_typed_v1("x86_64", names, group, COUNT(group), i & 3);
        assert(h && armature_size_v1(h) > 0 && coil_handle_release(h));
        reject("flag", extra, COUNT(extra), "unknown instruction");
        if (i == 3) {
            coil_runtime_collect(runtime);
            coil_runtime_stats(runtime, &warm);
        }
    }
    coil_runtime_collect(runtime);
    coil_runtime_stats(runtime, &after);
    assert(!warm.handles && !after.handles);
    assert(after.live_objects <= warm.live_objects && after.heap_bytes <= warm.heap_bytes);
}

int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    assert(group[67] == ARM_CALL && group[80] == ARM_CALL);
    assert(group[148] == ARM_CALL && group[153] == ARM_TRAP);
    const char *locations =
        "0\t-1\t10\t1\ttyped.coil\n"
        "0\t67\t11\t3\ttyped.coil\n"
        "0\t80\t12\t3\ttyped.coil\n"
        "3\t-1\t18\t1\ttyped.coil\n"
        "3\t148\t19\t2\ttyped.coil\n"
        "3\t153\t20\t2\ttyped.coil\n";
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    if (!strcmp(argv[1], "x86_64")) invalid(runtime);
    // A compatible newer minor carries the same required records.
    group[2] = 1;
    coil_handle h = argc == 4
        ? armature_compile_typed_debug_v1(argv[1], names, group, COUNT(group), atoi(argv[2]), locations)
        : armature_compile_typed_v1(argv[1], names, group, COUNT(group), atoi(argv[2]));
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s\n", armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}
