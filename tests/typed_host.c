// Produce a typed group directly from a C host, independent of Coil archives.
#include "armature.h"
#include "typed.h"
#include "../examples/checked_division.h"
#include "typed_scalars.h"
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

static const char cleanup_names[] =
    "typed_outer,typed_stage,typed_rotate,host_observe,host_replace,host_dispose,host_commit";
static int64_t cleanup[] = {
    ARM_FAILURE_HEADER(3, 4),
    ARM_OWNER, 4, ARM_OWNER, ARM_OWNER, ARM_OWNER, ARM_I32,
    ARM_TRY_OWNER, 4, ARM_ON_SUCCESS, ARM_OWNER, ARM_OWNER, ARM_I32,
    ARM_TRY_OWNER, 4, ARM_ON_SUCCESS, ARM_ON_SUCCESS, ARM_I32, ARM_BOOL,
    ARM_VOID, 2, ARM_BORROW, ARM_BORROW,
    ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_I32,
    ARM_VOID, 1, ARM_OWNER,
    ARM_VOID, 1, ARM_OWNER,

    // The caller returns the replacement or keeps the original.
    2, 1, ARM_CALL, 1, 4, 0, 1, 2, 3,
          ARM_CHECK_OWNER, 1, 1, 4, 1, 1, 0,
       1, ARM_OWNER, 0, ARM_RETURN, 0,

    // A repeated borrow precedes the conditional transfer. Always
    // release the two temporaries in reverse order before returning.
    3, 2, ARM_CALL, 3, 2, 0, 0, ARM_CALL, 4, 2, 0, 3,
          ARM_CHECK_OWNER, 1, 3, 5, 1, 2, 2, 3, 0, 1, 2,
       3, ARM_OWNER, ARM_OWNER, ARM_OWNER, 2,
          ARM_CALL, 5, 1, 2, ARM_CALL, 5, 1, 1, ARM_RETURN, 0,
       3, ARM_ON_SUCCESS, ARM_OWNER, ARM_OWNER, 2,
          ARM_CALL, 5, 1, 2, ARM_CALL, 5, 1, 1, ARM_RETURN_FAILURE,

    // A backedge swaps two conditional owners. Failure must preserve
    // both, while success releases one and returns the other.
    6, 0, ARM_JUMP, 1, 4, 0, 1, 2, 3,
       4, ARM_ON_SUCCESS, ARM_ON_SUCCESS, ARM_I32, ARM_BOOL, 0,
          ARM_BRANCH, 2, 2, 4, 0, 1, 2, 3, 3, 3, 0, 1, 3,
       4, ARM_ON_SUCCESS, ARM_ON_SUCCESS, ARM_I32, ARM_BOOL, 2,
          ARM_CONST, ARM_I32, 1, ARM_SUB, 2, 4, ARM_JUMP, 1, 4, 1, 0, 5, 3,
       3, ARM_ON_SUCCESS, ARM_ON_SUCCESS, ARM_BOOL, 0,
          ARM_BRANCH, 2, 4, 2, 0, 1, 5, 2, 0, 1,
       2, ARM_ON_SUCCESS, ARM_ON_SUCCESS, 1, ARM_CALL, 6, 1, 1, ARM_RETURN, 0,
       2, ARM_ON_SUCCESS, ARM_ON_SUCCESS, 0, ARM_RETURN_FAILURE,
};

static const char fallible_names[] =
    "typed_build,typed_merge,host_append,host_drop,host_read,merge_type";
static int64_t fallible[] = {
    ARM_TRY_HEADER(2, 4),
    ARM_I32, 2, ARM_OWNER, ARM_I32,
    ARM_OWNER, 4, ARM_OWNER, ARM_OWNER, ARM_OWNER, ARM_I64,
    ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_PAIR(ARM_I64, ARM_I64),
    ARM_VOID, 1, ARM_OWNER,
    ARM_I32, 1, ARM_BORROW,
    ARM_TRY_OWNER, 3, ARM_ON_SUCCESS, ARM_ON_SUCCESS, ARM_OWNER,

    // The failure edge carries the pre-call owner. Every successful
    // iteration moves the returned handle back to the loop header.
    4, 0, ARM_BRANCH, 1, 1, 2, 0, 1, 2, 1, 0,
       2, ARM_OWNER, ARM_I32, 6, ARM_CONST, ARM_I32, 1, ARM_SUB, 1, 2,
          ARM_ZEXT, 1, ARM_ZEXT, 3, ARM_MAKE_PAIR, 4, 5,
          ARM_CALL, 2, 2, 0, 6, ARM_CHECK_OWNER, 0, 2, 7, 3, 3, 1, 0,
       1, ARM_OWNER, 2, ARM_CALL, 4, 1, 0, ARM_CALL, 3, 1, 0, ARM_RETURN, 1,
       1, ARM_OWNER, 2, ARM_CALL, 3, 1, 0, ARM_CONST, ARM_I32, -1, ARM_RETURN, 2,

    // The callback always consumes the third input. On failure release
    // the second and give the caller the original first owner back.
    3, 1, ARM_INDIRECT, 3, 5, 3, 0, 1, 2,
          ARM_CHECK_OWNER, 1, 1, 4, 2, 2, 0, 1,
       1, ARM_OWNER, 0, ARM_RETURN, 0,
       2, ARM_OWNER, ARM_OWNER, 1, ARM_CALL, 3, 1, 1, ARM_RETURN, 0,
};

// Fallible acquisition has no conditional inputs. Keep the existing owner
// live across the call and release it only after successful replacement.
static int64_t acquire[] = {
    ARM_TRY_HEADER(1, 2),
    ARM_OWNER, 2, ARM_OWNER, ARM_I32,
    ARM_TRY_OWNER, 1, ARM_I32,
    ARM_VOID, 1, ARM_OWNER,
    3, 1, ARM_CALL, 1, 1, 1, ARM_CHECK_OWNER, 1, 2, 0, 2, 2, 1, 0,
       2, ARM_OWNER, ARM_OWNER, 1, ARM_CALL, 2, 1, 0, ARM_RETURN, 1,
       1, ARM_OWNER, 0, ARM_RETURN, 0,
};

static const char handle_names[] =
    "typed_push,typed_attempt,typed_apply,host_unique,host_copy,host_release,host_push,"
    "host_retain,host_sum";
// Compare with identical operations and raw ABI words, without verification.
static coil_handle compile_handles(const char *target, int flags, int checked) {
    int owner = checked ? ARM_OWNER : ARM_I64;
    int borrow = checked ? ARM_BORROW : ARM_I64;
    int64_t handles[] = {
        ARM_HANDLE_HEADER(3, 6),
        owner, 2, owner, ARM_I32,
        ARM_I32, 3, borrow, ARM_I32, ARM_BOOL,
        owner, 2, owner, ARM_I64,
        ARM_BOOL, 1, borrow,
        owner, 1, borrow,
        ARM_VOID, 1, owner,
        owner, 2, owner, ARM_I32,
        owner, 1, borrow,
        ARM_I32, 1, borrow,

        // Move the original or its private copy to a common update block.
        3, 1, ARM_CALL, 3, 1, 0,
              ARM_BRANCH, 2, 2, 2, 0, 1, 1, 2, 0, 1,
           2, owner, ARM_I32, 2, ARM_CALL, 4, 1, 0, ARM_CALL, 5, 1, 0,
              ARM_JUMP, 2, 2, 2, 1,
           2, owner, ARM_I32, 1, ARM_CALL, 6, 2, 0, 1, ARM_RETURN, 2,

        // Retain a borrow, move the current owner around a loop, and clean
        // up on both success and injected failure. Never reuse the old ID.
        6, 1, ARM_CALL, 7, 1, 0, ARM_JUMP, 1, 3, 3, 1, 2,
           3, owner, ARM_I32, ARM_BOOL, 0,
              ARM_BRANCH, 1, 2, 3, 0, 1, 2, 3, 2, 0, 2,
           3, owner, ARM_I32, ARM_BOOL, 3, ARM_CALL, 0, 2, 0, 1,
              ARM_CONST, ARM_I32, 1, ARM_SUB, 1, 4, ARM_JUMP, 1, 3, 3, 5, 2,
           2, owner, ARM_BOOL, 0, ARM_BRANCH, 1, 4, 1, 0, 5, 1, 0,
           1, owner, 2, ARM_CALL, 5, 1, 0, ARM_CONST, ARM_I32, -1, ARM_RETURN, 2,
           1, owner, 2, ARM_CALL, 8, 1, 0, ARM_CALL, 5, 1, 0, ARM_RETURN, 1,

        // Acquire another owner via a callback before releasing the input.
        1, 2, ARM_INDIRECT, 1, 7, 1, 0, ARM_CALL, 5, 1, 0, ARM_RETURN, 2,
    };
    if (!checked) handles[3] &= ~ARM_FEATURE_HANDLES;
    return armature_compile_typed_v1(target, handle_names, handles, COUNT(handles), flags);
}

#define TAGGED ARM_PAIR(ARM_I32, ARM_F32)
#define FLIPPED ARM_PAIR(ARM_F32, ARM_I32)
#define FLOATS ARM_PAIR(ARM_F32, ARM_F32)
#define EIGHT(t) t,t,t,t,t,t,t,t
#define PRESSURE(t) TAGGED, 11, EIGHT(t), TAGGED, FLOATS, FLIPPED
static const char slot_names[] =
    "typed_slot_loop,typed_value_loop,typed_slot_touch,typed_slot_pair,host_edit";
static int64_t slots[] = {
    ARM_SLOT_HEADER(4, 1),
    ARM_F32, 3, ARM_I32, ARM_F32, ARM_F32,
    ARM_F32, 3, ARM_I32, ARM_F32, ARM_F32,
    TAGGED, 3, ARM_I32, ARM_F32, ARM_I64,
    TAGGED, 2, ARM_I32, ARM_F32,
    ARM_VOID, 2, ARM_I64, ARM_I64,

    // The address crosses a join and a backedge. Both fields change.
    4, 3, ARM_SLOT, 8, 8, ARM_STORE, 3, 0, 0, ARM_STORE, 3, 4, 1,
          ARM_JUMP, 1, 2, 3, 2,
       2, ARM_I64, ARM_F32, 1, ARM_LOAD, ARM_I32, 0, 0,
          ARM_BRANCH, 2, 2, 2, 0, 1, 3, 1, 0,
       2, ARM_I64, ARM_F32, 7,
          ARM_LOAD, ARM_I32, 0, 0, ARM_CONST, ARM_I32, 1, ARM_SUB, 2, 3,
          ARM_STORE, 0, 0, 4, ARM_LOAD, ARM_F32, 0, 4, ARM_FADD, 6, 1,
          ARM_STORE, 0, 4, 7, ARM_JUMP, 1, 2, 0, 1,
       1, ARM_I64, 1, ARM_LOAD, ARM_F32, 0, 4, ARM_RETURN, 1,
    // Same computation supplied as scalar block arguments.
    4, 0, ARM_JUMP, 1, 3, 0, 1, 2,
       3, ARM_I32, ARM_F32, ARM_F32, 0,
          ARM_BRANCH, 0, 2, 3, 0, 1, 2, 3, 2, 0, 1,
       3, ARM_I32, ARM_F32, ARM_F32, 3,
          ARM_CONST, ARM_I32, 1, ARM_SUB, 0, 3, ARM_FADD, 1, 2,
          ARM_JUMP, 1, 3, 4, 5, 2,
       2, ARM_I32, ARM_F32, 0, ARM_RETURN, 1,
    // Both addresses escape to the same call and must stay distinct.
    1, 12, ARM_SLOT, 16, 16, ARM_SLOT, 8, 8,
           ARM_STORE, 3, 0, 0, ARM_STORE, 3, 4, 1, ARM_STORE, 3, 8, 2,
           ARM_STORE, 4, 0, 2, ARM_CALL, 4, 2, 3, 4,
           ARM_LOAD, ARM_I32, 3, 0, ARM_LOAD, ARM_F32, 3, 4,
           ARM_LOAD, ARM_I32, 4, 0, ARM_XOR, 10, 12,
           ARM_MAKE_PAIR, 13, 11, ARM_RETURN, 14,
    // A private record can stay entirely in registers.
    1, 6, ARM_SLOT, 8, 8, ARM_STORE, 2, 0, 0, ARM_STORE, 2, 4, 1,
          ARM_LOAD, ARM_I32, 2, 0, ARM_LOAD, ARM_F32, 2, 4,
          ARM_MAKE_PAIR, 5, 6, ARM_RETURN, 7,
};

// Each function overwrites the first operand in a 32-byte buffer.
// Keep the site above 32 bits to catch accidental truncation by I32 guards.
#define CHECK_SIG ARM_VOID, 1, ARM_I64
#define CHECK_SIGS CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG, CHECK_SIG
#define CHECK_BODY(w, op) 1, 4, ARM_LOAD, w, 0, 0, ARM_LOAD, w, 0, 16, \
    ARM_CHECKED, op, 1, 2, 0x100000000LL + (w) * 256 + (op), 18, ARM_STORE, 0, 0, 3, ARM_RETURN_VOID
#define CHECK_BODIES(w) CHECK_BODY(w, ARM_ADD), CHECK_BODY(w, ARM_SUB), CHECK_BODY(w, ARM_MUL), \
    CHECK_BODY(w, ARM_SDIV), CHECK_BODY(w, ARM_SREM), CHECK_BODY(w, ARM_SHL), \
    CHECK_BODY(w, ARM_ASHR), CHECK_BODY(w, ARM_IPOW), CHECK_BODY(w, ARM_BOUNDS)
static int64_t checked_widths[] = {
    ARM_CHECKED_WIDTHS_HEADER(18, 1),
    CHECK_SIGS, CHECK_SIGS, ARM_I64, 2, ARM_I64, ARM_I64,
    CHECK_BODIES(ARM_I32), CHECK_BODIES(ARM_I128)
};

// These scalar boundaries also work on Win64.
static int64_t wide[] = {
    ARM_SAT128_HEADER(13, 0),
    ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_I64, 2, ARM_I32, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_F32, 2, ARM_I64, ARM_I64,
    ARM_F32, 2, ARM_I64, ARM_I64,
    ARM_F64, 2, ARM_I64, ARM_I64,
    ARM_F64, 2, ARM_I64, ARM_I64,
    ARM_VOID, 2, ARM_I64, ARM_F32,
    ARM_VOID, 2, ARM_I64, ARM_F32,
    ARM_VOID, 2, ARM_I64, ARM_F64,
    ARM_VOID, 2, ARM_I64, ARM_F64,
    2, 5, ARM_JOIN128, 0, 1, ARM_ZEXT128, 2, ARM_MUL, 3, 4,
          ARM_WIDE_CONST, -1, 1, ARM_ADD, 5, 6, ARM_JUMP, 1, 1, 7,
       1, ARM_I128, 1, ARM_WORD128, 0, 1, ARM_RETURN, 1,
    1, 6, ARM_SEXT128, 0, ARM_ZEXT128, 1, ARM_ADD, 2, 3,
          ARM_CONST, ARM_I128, -1, ARM_SUB, 4, 5, ARM_WORD128, 6, 1, ARM_RETURN, 7,
    1, 4, ARM_LOAD, ARM_I128, 1, 0, ARM_ZEXT128, 2, ARM_ROTL, 3, 4,
          ARM_STORE, 0, 0, 5, ARM_RETURN_VOID,
    1, 6, ARM_LOAD, ARM_I128, 1, 0, ARM_LOAD, ARM_I128, 2, 0,
          ARM_UDIV, 3, 4, ARM_UREM, 3, 4,
          ARM_STORE, 0, 0, 5, ARM_STORE, 0, 16, 6, ARM_RETURN_VOID,
    1, 8, ARM_LOAD, ARM_I128, 1, 0, ARM_LOAD, ARM_I128, 2, 0,
          ARM_MUL, 3, 4, ARM_UMUL_HIGH, 4, 3, ARM_SMUL_HIGH, 3, 4,
          ARM_STORE, 0, 0, 5, ARM_STORE, 0, 16, 6, ARM_STORE, 0, 32, 7, ARM_RETURN_VOID,
    1, 2, ARM_JOIN128, 0, 1, ARM_SI_F32, 2, ARM_RETURN, 3,
    1, 2, ARM_JOIN128, 0, 1, ARM_UI_F32, 2, ARM_RETURN, 3,
    1, 2, ARM_JOIN128, 0, 1, ARM_SI_F64, 2, ARM_RETURN, 3,
    1, 2, ARM_JOIN128, 0, 1, ARM_UI_F64, 2, ARM_RETURN, 3,
    1, 2, ARM_SAT_I128, 1, ARM_STORE, 0, 0, 2, ARM_RETURN_VOID,
    1, 2, ARM_SAT_U128, 1, ARM_STORE, 0, 0, 2, ARM_RETURN_VOID,
    1, 2, ARM_SAT_I128, 1, ARM_STORE, 0, 0, 2, ARM_RETURN_VOID,
    1, 2, ARM_SAT_U128, 1, ARM_STORE, 0, 0, 2, ARM_RETURN_VOID,
};

// A scalar before the wide argument distinguishes AAPCS64 from Apple arm64.
static int64_t wide_abi[] = {
    ARM_I128_HEADER(2, 1),
    ARM_I128, 3, ARM_I64, ARM_I128, ARM_I64,
    ARM_I128, 4, ARM_I64, ARM_I128, ARM_I64, ARM_I64,
    ARM_I128, 3, ARM_I64, ARM_I128, ARM_I64,
    1, 1, ARM_CALL, 2, 3, 0, 1, 2, ARM_RETURN, 3,
    1, 2, ARM_CALL, 0, 3, 0, 1, 2, ARM_INDIRECT, 3, 2, 3, 2, 4, 0, ARM_RETURN, 5,
};

#define BUFFER_SIG ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64
#define KERNEL(shape) 1, 1, ARM_VECTOR, shape, 3, 0, 1, 2
static const char vector_names[] =
    "bytes16,shift8,reverse4,product2,mix4,divide2,copy4,delta4,reverse_words";
static int64_t vectors[] = {
    0x41524d54, 1, 19, ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_MEMORY |
    ARM_FEATURE_VECTORS | ARM_FEATURE_VECTOR_VALUES | ARM_FEATURE_I128, 0, 9, 0,
    BUFFER_SIG, BUFFER_SIG, BUFFER_SIG, BUFFER_SIG, BUFFER_SIG, BUFFER_SIG,
    ARM_VOID, 2, ARM_I64, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    KERNEL(ARM_I8X16), 2, ARM_ADD, 0, 1, ARM_XOR, 2, 0, 3, ARM_RETURN, 3,
    KERNEL(ARM_I16X8), 1, ARM_SHL, 0, 1, 2, ARM_RETURN, 3,
    KERNEL(ARM_I32X4), 2, ARM_ADD, 0, 1, ARM_PERMUTE, 2, 3, 2, 1, 0, 3, ARM_RETURN, 3,
    KERNEL(ARM_I64X2), 1, ARM_MUL, 0, 1, 2, ARM_RETURN, 3,
    KERNEL(ARM_F32X4), 2, ARM_FMUL, 1, 0, ARM_FADD, 2, 0, 3, ARM_RETURN, 3,
    KERNEL(ARM_F64X2), 1, ARM_FDIV, 0, 1, 2, ARM_RETURN, 3,
    1, 1, ARM_VECTOR, ARM_I32X4, 2, 0, 1, 0, 0, ARM_RETURN_VOID,
    2, 2, ARM_LOAD, ARM_VF32X4, 1, 4, ARM_LOAD, ARM_VF32X4, 2, 0,
          ARM_JUMP, 1, 3, 0, 3, 4,
       3, ARM_I64, ARM_VF32X4, ARM_VF32X4, 2,
          ARM_MAP, ARM_F32X4, 2, 1, 2, 1, ARM_FSUB, 0, 1, 2,
          ARM_STORE, 0, 4, 3, ARM_RETURN_VOID,
    1, 5, ARM_JOIN128, 0, 1, ARM_REINTERPRET, ARM_VI32X4, 2,
          ARM_MAP, ARM_I32X4, 1, 3, 1, ARM_PERMUTE, 0, 3, 2, 1, 0, 1,
          ARM_REINTERPRET, ARM_I128, 4, ARM_WORD128, 5, 0, ARM_RETURN, 6,
};

static const char switch_names[] =
    "typed_switch_i32,typed_switch_u32,typed_switch_twice,typed_switch_checked";
static int64_t switches[] = {
    ARM_SWITCH_HEADER(4, 0),
    ARM_I64, 3, ARM_I32, ARM_I64, ARM_I64,
    ARM_I32, 1, ARM_I32,
    ARM_I64, 4, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,

    // The target stays the same, but the selected edge permutes the
    // arguments. Only keys 0 and 1 can be merged into a single range.
    2, 1, ARM_ADD, 1, 2, ARM_SWITCH, 0, 5, 1, 2, 3, 3,
          INT32_MAX, 1, 2, 2, 1,
          0,         1, 2, 3, 2,
          INT32_MIN, 1, 2, 1, 2,
          1,         1, 2, 3, 2,
          -1,        1, 2, 3, 1,
       2, ARM_I64, ARM_I64, 1, ARM_SUB, 0, 1, ARM_RETURN, 2,

    // Unsigned I32 keys are zero-extended. An empty switch is a jump.
    3, 3, ARM_CONST, ARM_I32, 11, ARM_CONST, ARM_I32, 22, ARM_CONST, ARM_I32, 33,
          ARM_SWITCH_U, 0, 3, 1, 1, 0,
          UINT32_MAX,          1, 1, 1,
          0,                   1, 1, 2,
          INT64_C(2147483648), 1, 1, 3,
       1, ARM_I32, 0, ARM_SWITCH_U, 0, 0, 2, 1, 0,
       1, ARM_I32, 0, ARM_RETURN, 0,

    // Signed and unsigned trees share source block numbering. Forward
    // the second selector with the chosen pair of payloads.
    3, 0, ARM_SWITCH, 0, 3, 1, 3, 1, 2, 3,
          INT64_MIN, 1, 3, 1, 3, 2,
          INT64_MAX, 1, 3, 1, 0, 2,
          -1,        1, 3, 1, 3, 0,
       3, ARM_I64, ARM_I64, ARM_I64, 0, ARM_SWITCH_U, 0, 4, 2, 1, 0,
          -1,        2, 1, 1,
          0,         2, 1, 2,
          INT64_MIN, 2, 1, 1,
          INT64_MAX, 2, 1, 2,
       1, ARM_I64, 0, ARM_RETURN, 0,

    // Guard expansion must preserve the checked result as selector and
    // fallback argument, as well as both inputs on the other edges.
    2, 1, ARM_CHECKED, ARM_ADD, 0, 1, 42, -1, ARM_SWITCH, 2, 3, 1, 1, 2,
          INT64_MIN, 1, 1, 0,
          INT64_MAX, 1, 1, 1,
          0,         1, 1, 0,
       1, ARM_I64, 0, ARM_RETURN, 0,
};

static const char move_names[] =
    "typed_move,typed_move_live,typed_move_chain,typed_move_fixed,typed_move_difference";
static int64_t moves[] = {
    ARM_MOVE_HEADER(5, 0),
    BUFFER_SIG,
    ARM_I64, 4, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
    ARM_F64, 6, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_F64, ARM_F64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    ARM_F64, 2, ARM_F64, ARM_F64,

    1, 1, ARM_MOVE, 0, 1, 2, ARM_RETURN, 3,
    // Preserve the old byte and the seed. A second load must see the move
    // even though its zero result has no users.
    1, 6, ARM_LOAD_U8, ARM_I64, 0, 0, ARM_MOVE, 0, 1, 2,
          ARM_LOAD_U8, ARM_I64, 0, 0, ARM_ADD, 4, 3, ARM_ADD, 7, 6,
          ARM_XOR, 8, 2, ARM_RETURN, 9,
    // Two moves in one block with integer and floating values live across them.
    1, 3, ARM_MOVE, 1, 2, 3, ARM_MOVE, 0, 1, 3, ARM_CALL, 4, 2, 4, 5, ARM_RETURN, 8,
    1, 2, ARM_CONST, ARM_I64, 7, ARM_MOVE, 0, 1, 2, ARM_RETURN, 3,
    1, 1, ARM_FSUB, 0, 1, ARM_RETURN, 2,
};

static const char memory_names[] =
    "typed_prefix,typed_swap64,typed_flag,typed_narrow,typed_fields,typed_alias,typed_counted,host_step";
static int64_t memory[] = {
    ARM_MEMORY_HEADER(7, 1),
    ARM_F32, 3, ARM_I64, ARM_I32, ARM_F32,
    ARM_F64, 2, ARM_I64, ARM_F64,
    ARM_BOOL, 1, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_I64,
    TAGGED, 2, ARM_I64, TAGGED,
    ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
    ARM_F32, 19, ARM_I64, ARM_I32, ARM_BOOL, ARM_I64, ARM_I64, ARM_I64,
        ARM_I64, ARM_I64, ARM_I64, EIGHT(ARM_F32), ARM_F32, ARM_I64,
    ARM_F32, 2, ARM_F32, ARM_F32,

    // The accumulator crosses both a call and a backedge. Zero trips
    // must not dereference the pointer.
    4, 0, ARM_JUMP, 1, 3, 0, 1, 2,
       3, ARM_I64, ARM_I32, ARM_F32, 0,
          ARM_BRANCH, 1, 2, 3, 0, 1, 2, 3, 1, 2,
       3, ARM_I64, ARM_I32, ARM_F32, 7,
          ARM_LOAD, ARM_F32, 0, 0, ARM_CALL, 7, 2, 2, 3, ARM_STORE, 0, 0, 4,
          ARM_CONST, ARM_I64, 4, ARM_ADD, 0, 6, ARM_CONST, ARM_I32, 1, ARM_SUB, 1, 8,
          ARM_JUMP, 1, 3, 7, 9, 5,
       1, ARM_F32, 0, ARM_RETURN, 0,
    1, 2, ARM_LOAD, ARM_F64, 0, -8, ARM_STORE, 0, -8, 1, ARM_RETURN, 2,
    1, 2, ARM_LOAD, ARM_BOOL, 0, 1, ARM_STORE, 0, 2, 1, ARM_RETURN, 2,
    // Preserve each narrow store's full input as its result.
    1, 10, ARM_STORE8, 0, 1, 1, ARM_STORE16, 0, 2, 2,
           ARM_LOAD_S8, ARM_I64, 0, 1, ARM_LOAD_U8, ARM_I32, 0, 1,
           ARM_LOAD_S16, ARM_I32, 0, 2, ARM_LOAD_U16, ARM_I64, 0, 2,
           ARM_STORE, 0, 8, 4, ARM_STORE, 0, 16, 5,
           ARM_STORE, 0, 20, 6, ARM_STORE, 0, 24, 7, ARM_RETURN, 3,
    // Use logical IDs even after the compact pair expansion.
    1, 7, ARM_FIELD, 1, 0, ARM_FIELD, 1, 1,
          ARM_LOAD, ARM_I32, 0, 0, ARM_LOAD, ARM_F32, 0, 4,
          ARM_STORE, 0, 0, 2, ARM_STORE, 0, 4, 3, ARM_MAKE_PAIR, 4, 5, ARM_RETURN, 8,
    1, 2, ARM_STORE, 0, 0, 2, ARM_LOAD, ARM_I64, 1, 0, ARM_RETURN, 4,
    // Re-enter block zero with updated integer and F32 accumulators.
    // The last word, float and callback pointer arrive on the stack.
    2, 4, ARM_INDIRECT, 18, 7, 2, 9, 17,
          ARM_ADD, 0, 8, ARM_CONST, ARM_I32, 1, ARM_SUB, 1, 21,
          ARM_BRANCH, 22, 0, 19, 20,22,2,0,0,0,0,0,8, 19,9,9,9,9,9,9,9,17,18,
                          1, 3, 20, 2, 19,
       3, ARM_I64, ARM_BOOL, ARM_F32, 5,
          ARM_UI_F32, 0, ARM_BOOL_I32, 1, ARM_UI_F32, 4,
          ARM_FADD, 2, 3, ARM_FADD, 6, 5, ARM_RETURN, 7,
};

static const char compact_names[] =
    "typed_swap32,typed_apply32,typed_float32,typed_gp32,typed_fp32,"
    "typed_both32,typed_relay32,host_swap32,host_gp32,host_fp32,host_wide32";
static int64_t compact[] = {
    ARM_F32_PAIR_HEADER(7, 4),
    FLIPPED, 1, TAGGED,
    FLIPPED, 2, ARM_I64, TAGGED,
    FLOATS, 2, FLOATS, FLIPPED,
    PRESSURE(ARM_I64), PRESSURE(ARM_F32),
    FLIPPED, 1, TAGGED,
    FLOATS, 3, ARM_I64, FLOATS, FLIPPED,
    FLIPPED, 1, TAGGED,
    PRESSURE(ARM_I64), PRESSURE(ARM_F32),
    ARM_PAIR(ARM_I64, ARM_I64), 1, TAGGED,
    // Cross an edge with a reconstructed pair.
    2, 3, ARM_FIELD,0,1, ARM_FIELD,0,0, ARM_MAKE_PAIR,1,2, ARM_JUMP,1,1,3,
       1, FLIPPED, 0, ARM_RETURN,0,
    1, 5, ARM_CALL,7,1,1, ARM_FIELD,2,1, ARM_FIELD,2,0, ARM_MAKE_PAIR,3,4,
       ARM_INDIRECT,0,7,1,5, ARM_RETURN,6,
    1, 5, ARM_FIELD,0,1, ARM_FIELD,1,0, ARM_FADD,2,3, ARM_FIELD,0,0,
       ARM_MAKE_PAIR,4,5, ARM_RETURN,6,
    1, 1, ARM_CALL,8,11,7,1,2,3,4,5,6,0,8,9,10, ARM_RETURN,11,
    1, 1, ARM_CALL,9,11,7,1,2,3,4,5,6,0,8,9,10, ARM_RETURN,11,
    // Use both a hidden destination and a register result on Win64.
    1, 8, ARM_CALL,10,1,0, ARM_CALL,7,1,0, ARM_FIELD,1,0, ARM_TRUNC,3,
       ARM_FIELD,2,1, ARM_ADD,4,5, ARM_FIELD,2,0, ARM_MAKE_PAIR,7,6, ARM_RETURN,8,
    1, 1, ARM_INDIRECT,0,2,2,1,2, ARM_RETURN,3
};

#define ITEM ARM_PAIR(ARM_I64, ARM_F64)
#define REVERSED ARM_PAIR(ARM_F64, ARM_I64)
#define WORDS ARM_PAIR(ARM_I64, ARM_I64)
#define DOUBLES ARM_PAIR(ARM_F64, ARM_F64)
#define MIX_SIG ITEM, 2, ITEM, REVERSED
#define FIVE_SIG ARM_I64, 7, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, WORDS, ARM_I64
#define SEVEN_SIG ARM_I64, 9, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, WORDS, ARM_I64
#define FP_SIG ARM_F64, 9, ARM_F64, ARM_F64, ARM_F64, ARM_F64, ARM_F64, ARM_F64, ARM_F64, DOUBLES, ARM_F64
static const char arg_names[] =
    "typed_mix,typed_map,typed_five,typed_seven,typed_fp,typed_repeat,typed_shuffle,"
    "host_mix,host_five,host_seven,host_fp,shuffle_signature";
static int64_t pair_args[] = {
    ARM_PAIR_ARGS_HEADER(7, 5),
    MIX_SIG, ITEM, 3, ARM_I64, ITEM, REVERSED, FIVE_SIG, SEVEN_SIG, FP_SIG,
    ITEM, 2, ARM_I32, ITEM,
    ARM_BOOL, 19, EIGHT(ARM_I64), EIGHT(ARM_F32), ARM_I64, ARM_F32, ARM_I64,
    MIX_SIG, FIVE_SIG, SEVEN_SIG, FP_SIG,
    ARM_BOOL, 18, EIGHT(ARM_I64), EIGHT(ARM_F32), ARM_I64, ARM_F32,

    1, 7, ARM_FIELD, 0, 0, ARM_FIELD, 1, 1, ARM_ADD, 2, 3,
          ARM_FIELD, 0, 1, ARM_FIELD, 1, 0, ARM_FSUB, 5, 6,
          ARM_MAKE_PAIR, 4, 7, ARM_RETURN, 8,
    // Preserve the second input and the callback across a named call.
    1, 3, ARM_CALL, 7, 2, 1, 2, ARM_INDIRECT, 0, 7, 2, 3, 2,
          ARM_CALL, 0, 2, 4, 2, ARM_RETURN, 5,
    // Permute the scalars while the record straddles a register boundary.
    1, 1, ARM_CALL, 8, 7, 6, 1, 2, 3, 4, 5, 0, ARM_RETURN, 7,
    1, 1, ARM_CALL, 9, 9, 8, 1, 2, 3, 4, 5, 6, 7, 0, ARM_RETURN, 9,
    1, 1, ARM_CALL, 10, 9, 8, 1, 2, 3, 4, 5, 6, 7, 0, ARM_RETURN, 9,
    // Only external entry decodes the pair. Backedges pass the updated ID.
    2, 7, ARM_CONST, ARM_I32, 1, ARM_SUB, 0, 2, ARM_FIELD, 1, 0,
          ARM_CONST, ARM_I64, 3, ARM_ADD, 4, 5, ARM_FIELD, 1, 1, ARM_MAKE_PAIR, 6, 7,
          ARM_BRANCH, 0, 0, 2, 3, 8, 1, 1, 1,
       1, ITEM, 0, ARM_RETURN, 0,
    // Both banks overflow. Load the pointer from the final incoming
    // slot and duplicate stack values while swapping register pairs.
    1, 1, ARM_INDIRECT, 18, 11, 18, 16,16,3,2,4,5,6,7, 17,17,11,10,12,13,14,15, 0,8,
       ARM_RETURN, 19,
};

static const char pair_names[] =
    "typed_words,typed_doubles,typed_item,typed_flip,typed_join,typed_live,"
    "typed_route,typed_forward_words,typed_keep,host_item";
static int64_t pairs[] = {
    ARM_PAIR_HEADER(9, 1),
    ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64,
    ARM_PAIR(ARM_F64, ARM_F64), 2, ARM_F64, ARM_F64,
    ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_I64, ARM_F64,
    ARM_PAIR(ARM_F64, ARM_I64), 2, ARM_I64, ARM_F64,
    ARM_PAIR(ARM_I64, ARM_F64), 3, ARM_BOOL, ARM_I64, ARM_F64,
    ARM_PAIR(ARM_I64, ARM_F64), 3, ARM_I64, ARM_I64, ARM_F64,
    DOUBLES, 4, ARM_BOOL, ARM_I64, ARM_F64, ARM_F64,
    WORDS, 2, ARM_I64, ARM_I64,
    ITEM, 3, ARM_I64, ARM_I64, ARM_F64,
    ITEM, 2, ARM_I64, ARM_F64,

    1, 1, ARM_MAKE_PAIR, 1, 0, ARM_RETURN, 2,
    1, 1, ARM_MAKE_PAIR, 1, 0, ARM_RETURN, 2,
    1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2,
    // Extract the imported result and return it in reverse field order.
    1, 4, ARM_CALL, 9, 2, 0, 1,
          ARM_FIELD, 2, 1, ARM_FIELD, 2, 0, ARM_MAKE_PAIR, 3, 4, ARM_RETURN, 5,
    // A locally defined and an imported call feed a common pair parameter.
    4, 0, ARM_BRANCH, 0, 1, 2, 1, 2, 2, 2, 1, 2,
       2, ARM_I64, ARM_F64, 1, ARM_CALL, 2, 2, 0, 1, ARM_JUMP, 3, 1, 2,
       2, ARM_I64, ARM_F64, 1, ARM_CALL, 9, 2, 0, 1, ARM_JUMP, 3, 1, 2,
       1, ARM_PAIR(ARM_I64, ARM_F64), 0, ARM_RETURN, 0,
    // Both results must survive reuse of the target's ABI return storage.
    1, 9, ARM_CALL, 9, 2, 1, 2,
          ARM_INDIRECT, 0, 9, 2, 1, 2,
          ARM_FIELD, 3, 0, ARM_FIELD, 4, 0, ARM_ADD, 5, 6,
          ARM_FIELD, 3, 1, ARM_FIELD, 4, 1, ARM_FSUB, 8, 9,
          ARM_MAKE_PAIR, 7, 10, ARM_RETURN, 11,
    // Both exits return a call unchanged, one through a pointer.
    3, 0, ARM_BRANCH, 0, 1, 3, 1, 2, 3, 2, 2, 2, 3,
       3, ARM_I64, ARM_F64, ARM_F64, 1, ARM_INDIRECT, 0, 1, 2, 1, 2, ARM_RETURN, 3,
       2, ARM_F64, ARM_F64, 1, ARM_CALL, 1, 2, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_CALL, 0, 2, 0, 1, ARM_RETURN, 2,
    // A later call must not overwrite the actual result.
    1, 2, ARM_CALL, 9, 2, 1, 2, ARM_INDIRECT, 0, 9, 2, 1, 2, ARM_RETURN, 3,
};

static const char ffi_names[] =
    "typed_relay,typed_notify,typed_unit,typed_stack,typed_test,"
    "host_combine,host_record,host_stack,host_test,prototype_only";
static int64_t ffi[] = {
    ARM_FFI_HEADER(5, 5),
    ARM_F64, 5, ARM_I64, ARM_I64, ARM_F32, ARM_F64, ARM_BOOL,
    ARM_VOID, 2, ARM_I64, ARM_I64,
    ARM_I64, 1, ARM_I64,
    ARM_F64, 2, ARM_I64, ARM_F64,
    ARM_BOOL, 1, ARM_F32,
    // These five signatures have no bodies.
    ARM_F64, 4, ARM_I64, ARM_F32, ARM_F64, ARM_BOOL,
    ARM_VOID, 1, ARM_I64,
    ARM_F64, 18, ARM_I64, ARM_F64, ARM_I64, ARM_F64, ARM_I64, ARM_F64,
                 ARM_I64, ARM_F64, ARM_I64, ARM_F64, ARM_I64, ARM_F64,
                 ARM_I64, ARM_F64, ARM_I64, ARM_F64, ARM_I64, ARM_F64,
    ARM_BOOL, 1, ARM_F32,
    ARM_VOID, 1, ARM_I64,

    1, 2, ARM_CALL, 5, 4, 1, 2, 3, 4,
          ARM_INDIRECT, 0, 5, 4, 1, 2, 5, 4, ARM_RETURN, 6,
    1, 2, ARM_CALL, 6, 1, 1, ARM_INDIRECT, 0, 9, 1, 1, ARM_RETURN_VOID,
    1, 1, ARM_CALL, 6, 1, 0, ARM_RETURN, 1,
    1, 1, ARM_CALL, 7, 18, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
                            0, 1, 0, 1, 0, 1, 0, 1, ARM_RETURN, 2,
    1, 1, ARM_CALL, 8, 1, 0, ARM_RETURN, 1,
};

#define ONE(name, op, t, r) +1
#define NAME(name, op, t, r) "," #name
#define UNARY_SIG(name, op, t, r) ARM_##r, 1, ARM_##t,
#define BINARY_SIG(name, op, t, r) ARM_##r, 2, ARM_##t, ARM_##t,
#define UNARY_BODY(name, op, t, r) 1, 1, ARM_##op, 0, ARM_RETURN, 1,
#define BINARY_BODY(name, op, t, r) 1, 1, ARM_##op, 0, 1, ARM_RETURN, 2,
static const char scalar_names[] = SCALAR_CASES(NAME, NAME);
static int64_t scalars[] = {
    ARM_SCALAR_HEADER(0 SCALAR_CASES(ONE, ONE)),
    SCALAR_CASES(UNARY_SIG, BINARY_SIG)
    SCALAR_CASES(UNARY_BODY, BINARY_BODY)
};

static void reject_flags(const char *symbols, int64_t *data, int64_t size, const char *why,
                         int flags) {
    coil_handle h = armature_compile_typed_v1("x86_64", symbols, data, size, flags);
    assert(h && !armature_size_v1(h));
    const char *error = armature_error_v1(h);
    if (!error || !*error || !strstr(error, why)) {
        fprintf(stderr, "expected %s, received %s\n", why, error ? error : "(null)");
        abort();
    }
    assert(coil_handle_release(h));
}

static void reject(const char *symbols, int64_t *data, int64_t size, const char *why) {
    reject_flags(symbols, data, size, why, 1);
}

static void invalid_select(void) {
    int64_t pick[] = {ARM_SELECT_HEADER(1), ARM_I64, 3, ARM_BOOL, ARM_I64, ARM_I64,
                      1, 1, ARM_SELECT, 0, 1, 2, ARM_RETURN, 3};
    pick[2] = 25;
    reject("pick", pick, COUNT(pick), "version 1.26");
    pick[2] = 26;
    pick[3] = ARM_FEATURE_SCALARS;
    reject("pick", pick, COUNT(pick), "requires ARM_FEATURE_SELECT");
    pick[3] |= ARM_FEATURE_SELECT;
    for (int i = 14; i <= 16; ++i) {
        int64_t saved = pick[i];
        pick[i] = 3;
        reject("pick", pick, COUNT(pick), "invalid operand");
        pick[i] = saved;
    }
    pick[8] = ARM_I64;
    reject("pick", pick, COUNT(pick), "invalid operand");
    pick[8] = ARM_BOOL;
    pick[10] = ARM_I32;
    reject("pick", pick, COUNT(pick), "invalid operand");

    // A handle lowers to an I64 but must never escape through a scalar arm.
    int64_t handle[] = {ARM_HANDLE_HEADER(1, 0), ARM_I64, 3, ARM_BOOL, ARM_I64, ARM_BORROW,
                        1, 1, ARM_SELECT, 0, 1, 2, ARM_RETURN, 3};
    handle[2] = 26;
    handle[3] |= ARM_FEATURE_SELECT;
    reject("pick", handle, COUNT(handle), "received handle");
}

static void invalid_variadic_reporter(void) {
    // A generated guard reporter is an ordinary call, even if optimizing
    // the constant computation could remove that call entirely.
    int64_t words[] = {
        ARM_VARIADIC_HEADER(1, 1),
        ARM_I64, 0, ARM_I64, 2, ARM_I64, ARM_I64,
        1, 4, ARM_CONST, ARM_I64, 2, ARM_CONST, ARM_I64, 1,
        ARM_CHECKED, ARM_ADD, 0, 1, 42, 1,
        ARM_VARIADIC, -1, 1, 2, 0, 1, ARM_RETURN, 3,
    };
    words[3] |= ARM_FEATURE_CHECKED;
    reject("x,report", words, COUNT(words), "ordinary and variadic");
}

static void invalid_checked(void) {
    int64_t op[] = {ARM_CHECKED_HEADER(1, 1), ARM_I64, 2, ARM_I64, ARM_I64,
                    ARM_I64, 2, ARM_I64, ARM_I64,
                    1, 1, ARM_CHECKED, ARM_ADD, 0, 1, 555, 1, ARM_RETURN, 2};
    assert(op[17] == ARM_CHECKED);
    op[2] = 10;
    reject("x,report", op, COUNT(op), "version 1.11");
    op[2] = 11;
    op[3] &= ~ARM_FEATURE_CHECKED;
    reject("x,report", op, COUNT(op), "requires ARM_FEATURE_CHECKED");
    op[3] |= ARM_FEATURE_CHECKED;
    op[18] = ARM_IPOW;
    reject("x,report", op, COUNT(op), "requires ARM_FEATURE_POWER");
    op[3] |= ARM_FEATURE_POWER;
    reject("x,report", op, COUNT(op), "version 1.12");
    op[2] = 12;
    op[3] &= ~ARM_FEATURE_CHECKED;
    reject("x,report", op, COUNT(op), "and ARM_FEATURE_CHECKED");
    op[3] |= ARM_FEATURE_CHECKED;
    op[18] = ARM_BOUNDS;
    reject("x,report", op, COUNT(op), "require ARM_FEATURE_BOUNDS");
    op[3] |= ARM_FEATURE_BOUNDS;
    reject("x,report", op, COUNT(op), "version 1.13");
    op[2] = 13;
    op[3] &= ~(ARM_FEATURE_POWER | ARM_FEATURE_CHECKED);
    reject("x,report", op, COUNT(op), "and ARM_FEATURE_CHECKED");
    op[3] |= ARM_FEATURE_CHECKED;
    op[18] = ARM_AND;
    reject("x,report", op, COUNT(op), "unsupported checked");
    op[18] = ARM_ADD;
    op[20] = 2;
    reject("x,report", op, COUNT(op), "matching integer");
    op[20] = 1;
    op[7] = op[9] = op[10] = ARM_I32;
    reject("x,report", op, COUNT(op), "ARM_FEATURE_CHECKED_WIDTHS");
    op[3] |= ARM_FEATURE_CHECKED_WIDTHS;
    reject("x,report", op, COUNT(op), "version 1.18");
    op[2] = 18;
    op[10] = ARM_I64;
    reject("x,report", op, COUNT(op), "matching integer");
    op[7] = op[9] = op[10] = ARM_F64;
    reject("x,report", op, COUNT(op), "integer operands");
    op[7] = op[9] = op[10] = ARM_I64;
    op[22] = 0;
    reject("x,report", op, COUNT(op), "imported trap reporter");
    op[22] = 1;
    op[14] = ARM_F64;
    reject("x,report", op, COUNT(op), "trap reporter must accept");
    op[3] |= ARM_FEATURE_HANDLES;
    op[14] = ARM_BORROW;
    reject("x,report", op, COUNT(op), "scalar reporter");
    int64_t owned[] = {ARM_CHECKED_HEADER(1, 0), ARM_OWNER, 3, ARM_I64, ARM_I64, ARM_OWNER,
                       1, 1, ARM_CHECKED, ARM_SUB, 0, 1, 555, -1, ARM_RETURN, 2};
    owned[3] |= ARM_FEATURE_HANDLES;
    reject("x", owned, COUNT(owned), "no live owners");
}

static void invalid_failure(void) {
    int64_t fail[] = {ARM_FAILURE_HEADER(1, 0), ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
                      1, 0, ARM_RETURN_FAILURE};
    fail[2] = 9;
    reject("x", fail, COUNT(fail), "version 1.10");
    fail[2] = 10;
    fail[3] &= ~ARM_FEATURE_TRY_OWNER;
    reject("x", fail, COUNT(fail), "ARM_FEATURE_TRY_OWNER");
    fail[3] |= ARM_FEATURE_TRY_OWNER;
    fail[9] = ARM_OWNER;
    reject("x", fail, COUNT(fail), "unreleased owner at failure");
    fail[7] = ARM_OWNER;
    reject("x", fail, COUNT(fail), "requires an ARM_TRY_OWNER");
    fail[3] &= ~ARM_FEATURE_FAILURE;
    reject("x", fail, COUNT(fail), "requires ARM_FEATURE_FAILURE");
    int64_t consumed[] = {ARM_FAILURE_HEADER(1, 1), ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
                          ARM_VOID, 1, ARM_OWNER, 1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN_FAILURE};
    reject("x,drop", consumed, COUNT(consumed), "conditional owner consumed");
    // A new obligation with the same representation cannot replace a consumed input.
    consumed[10] = ARM_OWNER;
    reject("x,replace", consumed, COUNT(consumed), "conditional owner consumed");
    int64_t forge[] = {ARM_FAILURE_HEADER(1, 1), ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
                       ARM_OWNER, 1, ARM_OWNER,
                       2, 1, ARM_CALL, 1, 1, 0, ARM_JUMP, 1, 1, 1,
                       1, ARM_ON_SUCCESS, 0, ARM_RETURN_FAILURE};
    reject("x,replace", forge, COUNT(forge), "ownership mismatch from block");
    int64_t raw[] = {ARM_FAILURE_HEADER(1, 0), ARM_TRY_OWNER, 1, ARM_I64,
                     1, 0, ARM_RETURN, 0};
    reject("x", raw, COUNT(raw), "ownership mismatch at return");
    int64_t unchecked[] = {ARM_FAILURE_HEADER(1, 1), ARM_TRY_OWNER, 0, ARM_TRY_OWNER, 0,
                           1, 1, ARM_CALL, 1, 0, ARM_RETURN_FAILURE};
    reject("x,make", unchecked, COUNT(unchecked), "requires ARM_CHECK_OWNER");
}

static void invalid_fallible(void) {
    int64_t trial[] = {ARM_TRY_HEADER(1, 1), ARM_OWNER, 1, ARM_OWNER,
                       ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
                       2, 1, ARM_CALL, 1, 1, 0, ARM_CHECK_OWNER, 1, 1, 1, 1, 1, 0,
                       1, ARM_OWNER, 0, ARM_RETURN, 0};
    assert(trial[19] == ARM_CHECK_OWNER);
    trial[2] = 8;
    reject("x,y", trial, COUNT(trial), "version 1.9");
    trial[2] = 9;
    trial[3] &= ~ARM_FEATURE_HANDLES;
    reject("x,y", trial, COUNT(trial), "ARM_FEATURE_HANDLES");
    trial[3] = ARM_FEATURE_HANDLES | ARM_FEATURE_FFI;
    reject("x,y", trial, COUNT(trial), "ARM_FEATURE_TRY_OWNER");
    trial[3] |= ARM_FEATURE_TRY_OWNER;
    trial[7] = ARM_TRY_OWNER;
    reject("x,y", trial, COUNT(trial), "imported signature");
    trial[7] = ARM_OWNER;
    trial[10] = ARM_OWNER;
    reject("x,y", trial, COUNT(trial), "ARM_ON_SUCCESS");
    trial[10] = ARM_TRY_OWNER;
    trial[22] = 0;
    reject("x,y", trial, COUNT(trial), "consumed edge value");
    trial[22] = 1;
    trial[25] = 1;
    reject("x,y", trial, COUNT(trial), "consumed edge value");
    trial[25] = 0;
    trial[12] = ARM_OWNER;
    reject("x,y", trial, COUNT(trial), "consumed edge value");
    trial[12] = ARM_ON_SUCCESS;
    trial[19] = ARM_RETURN;
    reject("x,y", trial, COUNT(trial), "requires ARM_CHECK_OWNER");
    trial[14] = 2;
    trial[19] = ARM_CONST;
    trial[20] = ARM_I32;
    reject("x,y", trial, COUNT(trial), "immediately precede");
    int64_t alias[] = {ARM_TRY_HEADER(1, 1), ARM_OWNER, 1, ARM_OWNER,
                       ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_ON_SUCCESS,
                       1, 1, ARM_CALL, 1, 2, 0, 0, ARM_RETURN, 1};
    reject("x,y", alias, COUNT(alias), "ownership mismatch at call");
    alias[12] = ARM_BORROW;
    reject("x,y", alias, COUNT(alias), "ownership mismatch at call");
    int64_t wrong_block[] = {ARM_TRY_HEADER(1, 0), ARM_OWNER, 1, ARM_OWNER,
                             2, 0, ARM_JUMP, 1, 1, 0, 1, ARM_ON_SUCCESS, 0, ARM_RETURN, 0};
    reject("x", wrong_block, COUNT(wrong_block), "in an import");
    int64_t missing[] = {ARM_TRY_HEADER(1, 0), ARM_OWNER, 1, ARM_OWNER,
                         1, 0, ARM_CHECK_OWNER, 0, 1, 0, 0, 1, 0};
    reject("x", missing, COUNT(missing), "preceding fallible call");
}

static void invalid_projections(void) {
    int64_t words[] = {ARM_PROJECTION_HEADER(1, 1),
                       ARM_OWNER, 1, ARM_BORROW, ARM_BORROW, 1, ARM_BORROW,
                       1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1};
    reject("x,child", words, COUNT(words), "ownership mismatch at return");
    words[2] = 13;
    reject("x,child", words, COUNT(words), "version 1.14");
    words[2] = 14;
    words[3] &= ~ARM_FEATURE_HANDLES;
    reject("x,child", words, COUNT(words), "ARM_FEATURE_HANDLES");
    words[3] |= ARM_FEATURE_HANDLES;
    words[9] = ARM_OWNER;
    reject("x,child", words, COUNT(words), "projection requires a borrowed source");
    words[9] = ARM_BORROW;
    words[12] = ARM_I64;
    reject("x,child", words, COUNT(words), "borrowed first argument");
    words[7] = ARM_BORROW;
    reject("x,child", words, COUNT(words), "requires an import");
    int64_t extra[] = {ARM_PROJECTION_HEADER(1, 1), ARM_VOID, 0,
                       ARM_BORROW, 2, ARM_BORROW, ARM_OWNER, 1, 0, ARM_RETURN_VOID};
    reject("x,child", extra, COUNT(extra), "after the first");
}

static void invalid_local_projections(void) {
    int64_t identity[] = {ARM_LOCAL_PROJECTION_HEADER(1, 0),
                          ARM_BORROW, 1, ARM_BORROW, 1, 0, ARM_RETURN, 0};
    identity[2] = 29;
    reject("x", identity, COUNT(identity), "version 1.30");
    identity[2] = 30;
    identity[3] &= ~ARM_FEATURE_PROJECTIONS;
    reject("x", identity, COUNT(identity), "ARM_FEATURE_PROJECTIONS");
    identity[3] |= ARM_FEATURE_PROJECTIONS;
    identity[3] &= ~ARM_FEATURE_LOCAL_PROJECTIONS;
    reject("x", identity, COUNT(identity), "requires an import");
    identity[3] |= ARM_FEATURE_LOCAL_PROJECTIONS;
    identity[9] = ARM_OWNER;
    reject("x", identity, COUNT(identity), "borrowed first argument");
    int64_t ambiguous[] = {ARM_LOCAL_PROJECTION_HEADER(1, 0),
                           ARM_BORROW, 2, ARM_BORROW, ARM_BORROW, 1, 0, ARM_RETURN, 1};
    reject("x", ambiguous, COUNT(ambiguous), "after the first");

    // A borrowed return must come from the caller, even if every local
    // owner was released before the return.
    int64_t escape[] = {
        ARM_LOCAL_PROJECTION_HEADER(1, 3),
        ARM_BORROW, 1, ARM_BORROW, ARM_OWNER, 0,
        ARM_BORROW, 1, ARM_BORROW, ARM_VOID, 1, ARM_OWNER,
        1, 3, ARM_CALL, 1, 0, ARM_CALL, 2, 1, 1, ARM_CALL, 3, 1, 1, ARM_RETURN, 2,
    };
    reject("x,make,child,release", escape, COUNT(escape), "ownership mismatch at return");

    // A forward call to a generated projection must preserve the original
    // owner dependency when another projection is taken from its result.
    int64_t stale[] = {
        ARM_LOCAL_PROJECTION_HEADER(2, 3),
        ARM_I64, 1, ARM_OWNER, ARM_BORROW, 1, ARM_BORROW,
        ARM_BORROW, 1, ARM_BORROW, ARM_VOID, 1, ARM_OWNER, ARM_I64, 1, ARM_BORROW,
        1, 4, ARM_CALL, 1, 1, 0, ARM_CALL, 2, 1, 1,
              ARM_CALL, 3, 1, 0, ARM_CALL, 4, 1, 2, ARM_RETURN, 4,
        1, 1, ARM_CALL, 2, 1, 0, ARM_RETURN, 1,
    };
    reject("x,project,child,release,read", stale, COUNT(stale), "local projection");

    // Even forwarding the original obligation alongside the child cannot
    // give the child the lifetime of a caller-backed block parameter.
    int64_t edge[] = {
        ARM_LOCAL_PROJECTION_HEADER(1, 1),
        ARM_OWNER, 1, ARM_OWNER, ARM_BORROW, 1, ARM_BORROW,
        2, 1, ARM_CALL, 1, 1, 0, ARM_JUMP, 1, 2, 1, 0,
           2, ARM_BORROW, ARM_OWNER, 0, ARM_RETURN, 1,
    };
    reject("x,child", edge, COUNT(edge), "local projection");

    // Both orders consume the root in the call that observes its child.
    int64_t alias[] = {
        ARM_LOCAL_PROJECTION_HEADER(1, 3),
        ARM_VOID, 1, ARM_OWNER, ARM_BORROW, 1, ARM_BORROW,
        ARM_VOID, 2, ARM_BORROW, ARM_OWNER, ARM_VOID, 2, ARM_OWNER, ARM_BORROW,
        1, 2, ARM_CALL, 1, 1, 0, ARM_CALL, 2, 2, 1, 0, ARM_RETURN_VOID,
    };
    const char *symbols = "x,child,borrow_first,consume_first";
    reject(symbols, alias, COUNT(alias), "ownership mismatch at call");
    alias[COUNT(alias) - 5] = 3;
    alias[COUNT(alias) - 3] = 0;
    alias[COUNT(alias) - 2] = 1;
    reject(symbols, alias, COUNT(alias), "local projection");
}

static void invalid_handles(void) {
    int64_t identity[] = {ARM_HANDLE_HEADER(1, 0), ARM_OWNER, 1, ARM_OWNER, 1, 0, ARM_RETURN, 0};
    identity[2] = 7;
    reject("x", identity, COUNT(identity), "version 1.8");
    identity[2] = 8;
    identity[3] = ARM_FEATURE_HANDLES;
    reject("x", identity, COUNT(identity), "ARM_FEATURE_FFI");
    identity[3] = ARM_FEATURE_FFI;
    reject("x", identity, COUNT(identity), "ARM_FEATURE_HANDLES");
    identity[3] |= ARM_FEATURE_HANDLES;
    identity[9] = ARM_BORROW;
    reject("x", identity, COUNT(identity), "ownership mismatch at return");
    identity[7] = ARM_BORROW;
    reject("x", identity, COUNT(identity), "return a borrow");
    int64_t leak[] = {ARM_HANDLE_HEADER(1, 0), ARM_VOID, 1, ARM_OWNER, 1, 0, ARM_RETURN_VOID};
    reject("x", leak, COUNT(leak), "unreleased owner");
    int64_t trap[] = {ARM_HANDLE_HEADER(1, 0), ARM_VOID, 2, ARM_OWNER, ARM_I64,
                      1, 0, ARM_TRAP, 1, 1};
    reject("x", trap, COUNT(trap), "unreleased owner");
    int64_t forged[] = {ARM_HANDLE_HEADER(1, 0), ARM_OWNER, 0,
                        1, 1, ARM_CONST, ARM_OWNER, 0, ARM_RETURN, 0};
    reject("x", forged, COUNT(forged), "handle constant");
    int64_t arithmetic[] = {ARM_HANDLE_HEADER(1, 0), ARM_I64, 1, ARM_BORROW,
                            1, 1, ARM_ADD, 0, 0, ARM_RETURN, 1};
    reject("x", arithmetic, COUNT(arithmetic), "expected scalar");
    int64_t address[] = {ARM_HANDLE_HEADER(1, 0), ARM_I64, 1, ARM_BORROW,
                         1, 1, ARM_LOAD, ARM_I64, 0, 0, ARM_RETURN, 1};
    address[3] |= ARM_FEATURE_MEMORY;
    reject_flags("x", address, COUNT(address), "expected scalar", ARM_ALLOW_MEMORY);
    int64_t callback[] = {ARM_HANDLE_HEADER(1, 1), ARM_VOID, 1, ARM_BORROW, ARM_VOID, 0,
                          1, 1, ARM_INDIRECT, 0, 1, 0, ARM_RETURN_VOID};
    reject("x,y", callback, COUNT(callback), "expected scalar");
    int64_t expired[] = {ARM_HANDLE_HEADER(1, 1), ARM_OWNER, 1, ARM_OWNER, ARM_VOID, 1, ARM_OWNER,
                         1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 0};
    reject("x,drop", expired, COUNT(expired), "ownership mismatch at return");
    int64_t twice[] = {ARM_HANDLE_HEADER(1, 1), ARM_VOID, 1, ARM_OWNER, ARM_VOID, 1, ARM_OWNER,
                       1, 2, ARM_CALL, 1, 1, 0, ARM_CALL, 1, 1, 0, ARM_RETURN_VOID};
    reject("x,drop", twice, COUNT(twice), "ownership mismatch at call");
    int64_t alias[] = {ARM_HANDLE_HEADER(1, 1), ARM_VOID, 1, ARM_OWNER,
                       ARM_VOID, 2, ARM_BORROW, ARM_OWNER,
                       1, 1, ARM_CALL, 1, 2, 0, 0, ARM_RETURN_VOID};
    reject("x,y", alias, COUNT(alias), "ownership mismatch at call");
    alias[12] = ARM_OWNER;
    alias[13] = ARM_BORROW;
    reject("x,y", alias, COUNT(alias), "ownership mismatch at call");
    int64_t edge[] = {ARM_HANDLE_HEADER(1, 0), ARM_OWNER, 1, ARM_OWNER,
                      2, 0, ARM_JUMP, 1, 2, 0, 0, 2, ARM_OWNER, ARM_OWNER, 0, ARM_RETURN, 0};
    reject("x", edge, COUNT(edge), "consumed edge value");
    int64_t join[] = {ARM_HANDLE_HEADER(1, 0), ARM_I64, 1, ARM_OWNER,
                      2, 0, ARM_JUMP, 1, 1, 0, 1, ARM_I64, 0, ARM_RETURN, 0};
    reject("x", join, COUNT(join), "ownership mismatch from block 0 to block 1");
    int64_t dropped[] = {ARM_HANDLE_HEADER(1, 0), ARM_OWNER, 2, ARM_OWNER, ARM_BOOL,
                         2, 0, ARM_BRANCH, 1, 1, 1, 0, 1, 0, 1, ARM_OWNER, 0, ARM_RETURN, 0};
    reject("x", dropped, COUNT(dropped), "untransferred owner");
}

static void invalid_slots(void) {
    reject(slot_names, slots, COUNT(slots), "ARM_ALLOW_MEMORY");
    int64_t local[] = {ARM_TYPED_HEADER(1), ARM_I64, 0,
                       1, 3, ARM_SLOT, 8, 8, ARM_CONST, ARM_I64, 55,
                       ARM_STORE, 0, 0, 1, ARM_RETURN, 2};
    local[2] = 7;
    local[3] = ARM_FEATURE_MEMORY;
    reject_flags("x", local, COUNT(local), "ARM_FEATURE_SLOTS", ARM_ALLOW_MEMORY);
    local[3] = ARM_FEATURE_SLOTS;
    reject_flags("x", local, COUNT(local), "ARM_FEATURE_MEMORY", ARM_ALLOW_MEMORY);
    local[3] |= ARM_FEATURE_MEMORY;
    local[2] = 6;
    reject_flags("x", local, COUNT(local), "version 1.7", ARM_ALLOW_MEMORY);
    local[2] = 7;
    local[9] = 1;
    reject_flags("x", local, 12, "truncated", ARM_ALLOW_MEMORY);
    local[9] = 3;
    local[12] = 4;
    reject_flags("x", local, COUNT(local), "alignment", ARM_ALLOW_MEMORY);
    local[12] = 8;
    local[11] = 0;
    reject_flags("x", local, COUNT(local), "positive slot size", ARM_ALLOW_MEMORY);
    local[11] = -1;
    reject_flags("x", local, COUNT(local), "positive slot size", ARM_ALLOW_MEMORY);
    // A 64 KiB slot now fits without promotion. Exceed the entire
    // built-in frame budget by one byte to test rejection independently.
    local[11] = 64 * 1024;
    coil_handle ok = armature_compile_typed_v1("x86_64", "x", local, COUNT(local),
                                              ARM_ALLOW_MEMORY);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
    local[11] = 96 * 1024 + 1;
    reject_flags("x", local, COUNT(local), "target cannot emit", ARM_ALLOW_MEMORY);
    // When promoted, no actual frame storage is needed.
    ok = armature_compile_typed_v1("x86_64", "x", local, COUNT(local), ARM_ALLOW_MEMORY | 1);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
}

static void invalid_switches(void) {
    int64_t s[] = {ARM_SWITCH_HEADER(1, 0), ARM_I64, 2, ARM_I32, ARM_I64,
                   2, 0, ARM_SWITCH, 0, 2, 1, 1, 1,
                   4, 1, 1, 1, 7, 1, 1, 1,
                   1, ARM_I64, 0, ARM_RETURN, 0};
    assert(s[13] == ARM_SWITCH && s[23] == 7 && ARM_SWITCH == 8 && ARM_SWITCH_U == 9);
    s[2] = 20;
    reject("x", s, COUNT(s), "version 1.21");
    s[2] = 21;
    s[3] &= ~ARM_FEATURE_SWITCH;
    reject("x", s, COUNT(s), "ARM_FEATURE_SWITCH");
    s[3] |= ARM_FEATURE_SWITCH;
    reject("x", s, 14, "truncated");
    reject("x", s, 24, "truncated");
    s[15] = -1;
    reject("x", s, COUNT(s), "invalid count");
    s[15] = 7; // fewer than three words remaining per case
    reject("x", s, COUNT(s), "invalid count");
    s[15] = 2;
    s[14] = 2;
    reject("x", s, COUNT(s), "expected I32 or I64 switch selector");
    s[14] = 0;
    s[9] = ARM_F64;
    reject("x", s, COUNT(s), "expected I32 or I64 switch selector");
    s[9] = ARM_I32;
    s[23] = 4; // duplicates must be rejected even on redundant edges
    reject("x", s, COUNT(s), "duplicate switch key");
    s[23] = INT64_C(2147483648);
    reject("x", s, COUNT(s), "switch key out of range");
    s[23] = -INT64_C(2147483649);
    reject("x", s, COUNT(s), "switch key out of range");
    s[13] = ARM_SWITCH_U;
    s[23] = -1;
    reject("x", s, COUNT(s), "switch key out of range");
    s[23] = INT64_C(4294967296);
    reject("x", s, COUNT(s), "switch key out of range");
    s[23] = 7;
    // Check both the fallback and an arm that could otherwise be elided.
    for (int target = 16; target <= 24; target += 8) {
        s[target] = 2;
        reject("x", s, COUNT(s), "unknown target block");
        s[target] = 1;
        s[target + 2] = 0;
        reject("x", s, COUNT(s), "wrong type at edge");
        s[target + 2] = -1;
        reject("x", s, COUNT(s), "unknown terminator value");
        s[target + 2] = 1;
    }
    int64_t arity[] = {ARM_SWITCH_HEADER(1, 0), ARM_I64, 1, ARM_I64,
                       2, 0, ARM_SWITCH, 0, 1, 1, 1, 0, 7, 1, 0,
                       1, ARM_I64, 0, ARM_RETURN, 0};
    reject("x", arity, COUNT(arity), "wrong argument count");

    // Block 3 will exist after lowering the first switch. It must remain
    // inaccessible to producer edges, including those on later switches.
    int64_t hidden[] = {ARM_SWITCH_HEADER(1, 0), BUFFER_SIG,
                        3, 0, ARM_SWITCH, 0, 2, 1, 1, 0, 4, 1, 1, 1, 8, 1, 1, 2,
                        1, ARM_I64, 0, ARM_SWITCH, 0, 1, 2, 1, 0, 5, 3, 1, 0,
                        1, ARM_I64, 0, ARM_RETURN, 0};
    reject("x", hidden, COUNT(hidden), "unknown target block 3");

    // Every arm independently transfers the same owner, exactly once.
    s[3] |= ARM_FEATURE_HANDLES;
    s[7] = s[10] = s[28] = ARM_OWNER;
    coil_handle ok = armature_compile_typed_v1("x86_64", "x", s, COUNT(s), 1);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
    s[14] = 1;
    reject("x", s, COUNT(s), "expected scalar, received handle");
    s[14] = 0;
    s[9] = ARM_I64;
    s[26] = 0;
    reject("x", s, COUNT(s), "untransferred owner");
    s[26] = 1;
    s[18] = 0;
    reject("x", s, COUNT(s), "untransferred owner");

    // Logical ID 6 is out of bounds even though compact pair expansion
    // creates additional physical values before the switch.
    int64_t pair[] = {ARM_F32_PAIR_HEADER(1, 0), ARM_F32, 2, ARM_I32, ARM_F32,
                      2, 4, ARM_MAKE_PAIR, 0, 1, ARM_FIELD, 2, 0, ARM_FIELD, 2, 1,
                      ARM_CONST, ARM_F32, 0, ARM_SWITCH, 3, 1, 1, 1, 5, -11, 1, 1, 4,
                      1, ARM_F32, 0, ARM_RETURN, 0};
    pair[2] = 21;
    pair[3] |= ARM_FEATURE_SWITCH;
    ok = armature_compile_typed_v1("x86_64", "x", pair, COUNT(pair), 0);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
    assert(pair[34] == 4);
    pair[34] = 6;
    reject("x", pair, COUNT(pair), "unknown terminator value");
}

static void invalid_moves(void) {
    int64_t m[] = {ARM_MOVE_HEADER(1, 0), BUFFER_SIG,
                   1, 1, ARM_MOVE, 0, 1, 2, ARM_RETURN, 3};
    assert(m[14] == ARM_MOVE && ARM_MOVE == 113 && ARM_FEATURE_MOVE == 524288);
    reject("x", m, COUNT(m), "ARM_ALLOW_MEMORY");
    m[2] = 19;
    reject_flags("x", m, COUNT(m), "version 1.20", ARM_ALLOW_MEMORY);
    m[2] = 20;
    m[3] &= ~ARM_FEATURE_MEMORY;
    reject_flags("x", m, COUNT(m), "version 1.20", ARM_ALLOW_MEMORY);
    m[3] |= ARM_FEATURE_MEMORY;
    m[3] &= ~ARM_FEATURE_MOVE;
    reject_flags("x", m, COUNT(m), "ARM_FEATURE_MOVE", ARM_ALLOW_MEMORY);
    m[3] |= ARM_FEATURE_MOVE;
    for (int i = 0; i < 3; ++i) {
        reject_flags("x", m, 15 + i, "truncated", ARM_ALLOW_MEMORY);
        m[15 + i] = -1;
        reject_flags("x", m, COUNT(m), "expected I64 move operand", ARM_ALLOW_MEMORY);
        m[15 + i] = 3; // the result itself
        reject_flags("x", m, COUNT(m), "expected I64 move operand", ARM_ALLOW_MEMORY);
        m[15 + i] = i;
        m[9 + i] = ARM_I32;
        reject_flags("x", m, COUNT(m), "expected I64 move operand", ARM_ALLOW_MEMORY);
        m[3] |= ARM_FEATURE_HANDLES;
        m[9 + i] = ARM_BORROW;
        reject_flags("x", m, COUNT(m), "expected scalar, received handle", ARM_ALLOW_MEMORY);
        m[9 + i] = ARM_OWNER;
        reject_flags("x", m, COUNT(m), "expected scalar, received handle", ARM_ALLOW_MEMORY);
        m[9 + i] = ARM_I64;
        m[3] &= ~ARM_FEATURE_HANDLES;
    }
    // Each ordinary call must use its own signature. Borrow before the
    // move, consume afterward and return the move's scalar zero.
    int64_t owned[] = {ARM_MOVE_HEADER(1, 2), ARM_I64, 4, ARM_I64, ARM_I64, ARM_I64, ARM_OWNER,
                       ARM_VOID, 1, ARM_BORROW, ARM_VOID, 1, ARM_OWNER,
                       1, 3, ARM_CALL, 1, 1, 3, ARM_MOVE, 0, 1, 2,
                       ARM_CALL, 2, 1, 3, ARM_RETURN, 5};
    owned[3] |= ARM_FEATURE_HANDLES;
    coil_handle ok = armature_compile_typed_v1("x86_64", "x,inspect,drop", owned, COUNT(owned),
                                              ARM_ALLOW_MEMORY | 1);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
}

static void invalid_memory(void) {
    reject(memory_names, memory, COUNT(memory), "ARM_ALLOW_MEMORY");
    int64_t load[] = {ARM_TYPED_HEADER(1), ARM_I32, 1, ARM_I64,
                      1, 1, ARM_LOAD, ARM_I32, 0, 0, ARM_RETURN, 1};
    reject_flags("x", load, COUNT(load), "ARM_FEATURE_MEMORY", ARM_ALLOW_MEMORY);
    load[3] = ARM_FEATURE_MEMORY;
    load[2] = 5;
    reject_flags("x", load, COUNT(load), "version 1.6", ARM_ALLOW_MEMORY);
    load[2] = 6;
    // A standalone memory producer need not enable calls or include imports.
    coil_handle ok = armature_compile_typed_v1("x86_64", "x", load, COUNT(load),
                                              ARM_ALLOW_MEMORY);
    assert(ok && armature_size_v1(ok) > 0 && coil_handle_release(ok));
    reject_flags("x", load, COUNT(load), "unknown Armature", 8);
    reject_flags("x", load, 14, "truncated", ARM_ALLOW_MEMORY);
    load[14] = INT64_C(2147483648);
    reject_flags("x", load, COUNT(load), "invalid operand", ARM_ALLOW_MEMORY);
    load[14] = -INT64_C(2147483649);
    reject_flags("x", load, COUNT(load), "invalid operand", ARM_ALLOW_MEMORY);
    load[14] = 0;
    load[8] = ARM_I32;
    reject_flags("x", load, COUNT(load), "invalid operand", ARM_ALLOW_MEMORY);
    load[8] = ARM_I64;
    load[11] = ARM_LOAD_U8;
    load[12] = ARM_F32;
    reject_flags("x", load, COUNT(load), "invalid operand", ARM_ALLOW_MEMORY);
    load[12] = ARM_I32;
    load[13] = -1;
    reject_flags("x", load, COUNT(load), "invalid operand", ARM_ALLOW_MEMORY);
    int64_t store[] = {ARM_MEMORY_HEADER(1, 0), ARM_VOID, 2, ARM_I64, TAGGED,
                       1, 1, ARM_STORE, 0, 4, 1, ARM_RETURN_VOID};
    reject_flags("x", store, COUNT(store), "store record fields", ARM_ALLOW_MEMORY);
    store[15] = ARM_STORE8;
    store[18] = -1;
    reject_flags("x", store, COUNT(store), "invalid operand", ARM_ALLOW_MEMORY);
}

static void invalid_wide(void) {
    int64_t sat[] = {ARM_SAT128_HEADER(1, 0), ARM_I64, 1, ARM_F64, 1, 2,
                     ARM_SAT_I128, 0, ARM_WORD128, 1, 0, ARM_RETURN, 2};
    coil_handle high = armature_compile_typed_v1("x86_64", "high", sat, COUNT(sat), 0);
    assert(high && armature_size_v1(high) > 0 && coil_handle_release(high));
    sat[2] = 16;
    reject("x", sat, COUNT(sat), "version 1.17");
    sat[2] = 17;
    sat[3] &= ~ARM_FEATURE_I128;
    reject("x", sat, COUNT(sat), "ARM_FEATURE_I128");
    sat[3] |= ARM_FEATURE_I128;
    sat[3] &= ~ARM_FEATURE_SAT128;
    reject("x", sat, COUNT(sat), "ARM_FEATURE_SAT128");
    sat[3] |= ARM_FEATURE_SAT128;
    sat[9] = ARM_I64;
    reject("x", sat, COUNT(sat), "invalid operand");

    int64_t w[] = {ARM_I128_HEADER(1, 0), ARM_I64, 2, ARM_I64, ARM_I64, 1, 2,
                   ARM_JOIN128, 0, 1, ARM_WORD128, 2, 1, ARM_RETURN, 3};
    for (int64_t i = 0; i < COUNT(w); ++i) reject("x", w, i, "");
    w[2] = 15;
    reject("x", w, COUNT(w), "version 1.16");
    w[2] = 16;
    w[3] &= ~ARM_FEATURE_I128;
    reject("x", w, COUNT(w), "ARM_FEATURE_I128");
    w[7] = ARM_I128;
    reject("x", w, COUNT(w), "ARM_FEATURE_I128");
    w[7] = ARM_I64;
    w[3] |= ARM_FEATURE_I128 | ARM_FEATURE_PAIRS;
    w[18] = 2;
    reject("x", w, COUNT(w), "word index");
    w[18] = 1;
    w[16] = ARM_FIELD;
    reject("x", w, COUNT(w), "ARM_WORD128");
    w[16] = ARM_WORD128;
    w[13] = ARM_MAKE_PAIR;
    reject("x", w, COUNT(w), "expected I128");
    w[13] = ARM_JOIN128;
    w[9] = ARM_I32;
    reject("x", w, COUNT(w), "invalid operand");
    w[3] |= ARM_FEATURE_HANDLES;
    w[9] = ARM_BORROW;
    reject("x", w, COUNT(w), "received handle");
    coil_handle h = armature_compile_typed_v1("x86_64-windows", "wrap,relay,host_wide",
                                              wide_abi, COUNT(wide_abi), 0);
    assert(h && !armature_size_v1(h) && strstr(armature_error_v1(h), "scalar wrappers"));
    assert(coil_handle_release(h));
}

static coil_handle managed_pairs(const char *arch, int flags) {
    // ID 0 is the input owner, 1 the imported pair, 2 and 3 its fields.
    // Keep the scalar projection live through the observer and both drops.
    #define ACQUIRE(index) ARM_CALL, index, 1, 0, ARM_FIELD, 1, 0, ARM_FIELD, 1, 1
    #define DROP(id) ARM_CALL, 18, 1, id
    #define MIXED(index, owner, value) 1, 6, ACQUIRE(index), \
        ARM_CALL, 17, 2, owner, 0, DROP(owner), DROP(0), ARM_RETURN, value
    int64_t input[] = {
        ARM_BORROW_RESULT_HEADER(12, 10), 18,
        ARM_I64, 1, ARM_OWNER, ARM_I64, 1, ARM_OWNER, ARM_I64, 1, ARM_OWNER,
        ARM_F64, 1, ARM_OWNER, ARM_F64, 2, ARM_OWNER, ARM_I64,
        ARM_PAIR(ARM_OWNER, ARM_OWNER), 2, ARM_OWNER, ARM_PAIR(ARM_OWNER, ARM_OWNER),
        ARM_PAIR(ARM_OWNER, ARM_OWNER), 1, ARM_PAIR(ARM_OWNER, ARM_OWNER),
        ARM_PAIR(ARM_F64, ARM_OWNER), 2, ARM_PAIR(ARM_OWNER, ARM_F64), ARM_PAIR(ARM_F64, ARM_OWNER),
        ARM_I64, 2, ARM_PAIR(ARM_BORROW, ARM_OWNER), ARM_I64,
        ARM_I64, 1, ARM_PAIR(ARM_BORROW, ARM_I64),
        ARM_I64, 1, ARM_PAIR(ARM_BORROW, ARM_BORROW),
        ARM_I64, 1, ARM_OWNER, // managed_ob
        ARM_PAIR(ARM_OWNER, ARM_OWNER), 1, ARM_BORROW,
        ARM_PAIR(ARM_OWNER, ARM_I64), 1, ARM_BORROW,
        ARM_PAIR(ARM_I64, ARM_OWNER), 1, ARM_BORROW,
        ARM_PAIR(ARM_OWNER, ARM_F64), 1, ARM_BORROW,
        ARM_PAIR(ARM_F64, ARM_OWNER), 1, ARM_BORROW,
        ARM_I64, 2, ARM_BORROW, ARM_BORROW,
        ARM_VOID, 1, ARM_OWNER,
        ARM_I64, 1, ARM_PAIR(ARM_BORROW, ARM_I64),
        ARM_I64, 1, ARM_PAIR(ARM_BORROW, ARM_BORROW),
        ARM_PAIR(ARM_OWNER, ARM_BORROW), 1, ARM_BORROW,
        1, 7, ACQUIRE(12), ARM_CALL, 17, 2, 2, 3, DROP(3), DROP(2), DROP(0), ARM_RETURN, 4,
        MIXED(13, 2, 3), MIXED(14, 3, 2), MIXED(15, 2, 3),
        // One extra input for the callback. The F64 field is ID 3.
        1, 6, ARM_INDIRECT, 1, 16, 1, 0, ARM_FIELD, 2, 0, ARM_FIELD, 2, 1,
        ARM_CALL, 17, 2, 4, 0, DROP(4), DROP(0), ARM_RETURN, 3,
        // Outer retains only ID 0 while the inner frame owns the pair.
        // After the call it owns all three until the explicit drop.
        1, 9, ARM_FIELD, 1, 0, ARM_FIELD, 1, 1, ARM_MAKE_PAIR, 2, 3, ARM_CALL, 6, 1, 4,
        ARM_FIELD, 5, 0, ARM_FIELD, 5, 1, ARM_CALL, 17, 2, 6, 7, DROP(0),
        ARM_MAKE_PAIR, 6, 7, ARM_RETURN, 10,
        // Inner inspects and returns both owners in reverse order.
        1, 4, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_CALL, 17, 2, 1, 2,
        ARM_MAKE_PAIR, 2, 1, ARM_RETURN, 4,
        // Two mixed parameters must be split in signature order.
        1, 8, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_FIELD, 1, 0, ARM_FIELD, 1, 1,
        ARM_CALL, 17, 2, 2, 5, ARM_FADD, 3, 4, DROP(5), ARM_MAKE_PAIR, 7, 2, ARM_RETURN, 9,
        // The outer frame keeps its one owner through both calls.
        1, 5, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_MAKE_PAIR, 2, 1,
        ARM_CALL, 9, 1, 4, DROP(3), ARM_RETURN, 5,
        1, 4, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_MAKE_PAIR, 1, 2,
        ARM_CALL, 19, 1, 3, ARM_RETURN, 4,
        // Swap the two borrowed fields before entering the C observer.
        1, 4, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, ARM_MAKE_PAIR, 2, 1,
        ARM_CALL, 20, 1, 3, ARM_RETURN, 4,
        // The borrowed field (3) is live through inspect, but neither
        // normal return nor exception cleanup should release it.
        1, 6, ACQUIRE(21), ARM_CALL, 17, 2, 2, 3, DROP(2), DROP(0), ARM_RETURN, 4,
    };
    #undef MIXED
    #undef DROP
    #undef ACQUIRE
    input[3] |= ARM_FEATURE_CLEANUP;
    int64_t count = COUNT(input);
    if (!(flags & 2)) {
        // The ordinary handle ABI has no release index in its header.
        input[3] &= ~ARM_FEATURE_CLEANUP;
        memmove(input + 7, input + 8, (count - 8) * sizeof(*input));
        --count;
    }
    return armature_compile_typed_v1(arch,
        "managed_oo,managed_oi,managed_io,managed_of,managed_fo,"
        "transfer_outer,transfer_inner,transfer_mixed,"
        "borrow_outer,borrow_inner,borrow_swap,managed_ob,"
        "acquire_oo,acquire_oi,acquire_io,acquire_of,callback_type,inspect_pair,drop_managed,"
        "observe_number,observe_both,acquire_ob",
        input, count, flags);
}

static void invalid_managed_pairs(void) {
    const char *names = "read,acquire,drop";
    // ID 0 is a managed pair, ID 1 its owner and ID 2 the raw word.
    #define READER ARM_MANAGED_PAIR_HEADER(1, 2), ARM_I64, 0, \
        ARM_PAIR(ARM_OWNER, ARM_I64), 0, ARM_VOID, 1, ARM_OWNER
    #define SPLIT ARM_CALL, 1, 0, ARM_FIELD, 0, 0, ARM_FIELD, 0, 1
    #define RELEASE ARM_CALL, 2, 1, 1
    int64_t v[] = {READER, 1, 4, SPLIT, RELEASE, ARM_RETURN, 2};
    coil_handle h = armature_compile_typed_v1("x86_64", names, v, COUNT(v), 1);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    v[2] = 22;
    reject(names, v, COUNT(v), "managed pair");
    v[2] = 23;
    const int required[] = {ARM_FEATURE_MANAGED_PAIRS, ARM_FEATURE_HANDLES, ARM_FEATURE_PAIRS};
    for (int i = 0; i < COUNT(required); ++i) {
        v[3] &= ~required[i];
        reject(names, v, COUNT(v), "");
        v[3] |= required[i];
    }
    const int invalid_fields[] = {ARM_BORROW, ARM_TRY_OWNER, ARM_ON_SUCCESS, ARM_I32, ARM_F32};
    for (int i = 0; i < COUNT(invalid_fields); ++i) {
        v[11] = invalid_fields[i];
        reject(names, v, COUNT(v), "");
    }
    v[11] = ARM_I64;
    // Skipping even a raw field, delaying a projection or reusing the
    // original aggregate would let a caller bypass the ownership check.
    int64_t skipped[] = {READER, 1, 4, ARM_CALL, 1, 0, ARM_FIELD, 0, 0,
                         RELEASE, ARM_CONST, ARM_I64, 9, ARM_RETURN, 3};
    int64_t delayed[] = {READER, 1, 5, ARM_CALL, 1, 0, ARM_FIELD, 0, 0,
                         ARM_CONST, ARM_I64, 9, ARM_FIELD, 0, 1, RELEASE, ARM_RETURN, 3};
    int64_t reversed[] = {READER, 1, 4, ARM_CALL, 1, 0, ARM_FIELD, 0, 1,
                          ARM_FIELD, 0, 0, ARM_CALL, 2, 1, 2, ARM_RETURN, 1};
    int64_t reuse[] = {READER, 1, 5, SPLIT, RELEASE, ARM_FIELD, 0, 1, ARM_RETURN, 4};
    int64_t leak[] = {READER, 1, 3, SPLIT, ARM_RETURN, 2};
    int64_t twice[] = {READER, 1, 5, SPLIT, RELEASE, RELEASE, ARM_RETURN, 2};
    int64_t raw[] = {READER, 1, 5, SPLIT, ARM_ADD, 1, 2, RELEASE, ARM_RETURN, 3};
    reject(names, skipped, COUNT(skipped), "");
    reject(names, delayed, COUNT(delayed), "");
    reject(names, reversed, COUNT(reversed), "");
    reject(names, reuse, COUNT(reuse), "");
    reject(names, leak, COUNT(leak), "");
    reject(names, twice, COUNT(twice), "");
    reject(names, raw, COUNT(raw), "");
    #undef RELEASE
    #undef SPLIT
    #undef READER
    // Returning the first owner accounts for it, but the second field
    // must still be projected before the block terminates.
    int64_t partial[] = {ARM_MANAGED_PAIR_HEADER(1, 1), ARM_OWNER, 0,
                         ARM_PAIR(ARM_OWNER, ARM_I64), 0,
                         1, 2, ARM_CALL, 1, 0, ARM_FIELD, 0, 0, ARM_RETURN, 1};
    reject("local,get", partial, COUNT(partial), "");
    int64_t defined[] = {ARM_MANAGED_PAIR_HEADER(1, 0), ARM_PAIR(ARM_OWNER, ARM_I64),
                         2, ARM_I64, ARM_I64, 1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    reject("local", defined, COUNT(defined), "");
    int64_t argument[] = {ARM_MANAGED_PAIR_HEADER(1, 1), ARM_VOID, 0,
                          ARM_VOID, 1, ARM_PAIR(ARM_I64, ARM_OWNER), 1, 0, ARM_RETURN_VOID};
    argument[3] |= ARM_FEATURE_PAIR_ARGS;
    reject("local,take", argument, COUNT(argument), "");
}

static void invalid_pair_transfers(void) {
    #define OO ARM_PAIR(ARM_OWNER, ARM_OWNER)
    #define OI ARM_PAIR(ARM_OWNER, ARM_I64)
    #define IO ARM_PAIR(ARM_I64, ARM_OWNER)
    #define PROJECT(id) ARM_FIELD, id, 0, ARM_FIELD, id, 1
    int64_t valid[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OO, 1, OO,
                       1, 3, PROJECT(0), ARM_MAKE_PAIR, 2, 1, ARM_RETURN, 3};
    coil_handle h = armature_compile_typed_v1("x86_64", "swap", valid, COUNT(valid), 0);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    valid[2] = 23;
    reject("swap", valid, COUNT(valid), "");
    valid[2] = 24;
    const int required[] = {ARM_FEATURE_PAIR_TRANSFERS, ARM_FEATURE_MANAGED_PAIRS, ARM_FEATURE_PAIR_ARGS};
    for (int i = 0; i < COUNT(required); ++i) {
        valid[3] &= ~required[i];
        reject("swap", valid, COUNT(valid), "");
        valid[3] |= required[i];
    }
    // A definition can return a managed pair without accepting one.
    int64_t create[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OI, 2, ARM_OWNER, ARM_I64,
                        1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    create[3] &= ~ARM_FEATURE_PAIR_ARGS;
    h = armature_compile_typed_v1("x86_64", "create", create, COUNT(create), 1);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    create[3] &= ~ARM_FEATURE_PAIR_TRANSFERS;
    reject("create", create, COUNT(create), "");

    int64_t delayed[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OO, 1, OO,
                         1, 4, ARM_CONST, ARM_I64, 0, PROJECT(0), ARM_MAKE_PAIR, 2, 3, ARM_RETURN, 4};
    int64_t unordered[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OO, 2, OI, IO,
                           1, 5, PROJECT(1), PROJECT(0), ARM_MAKE_PAIR, 3, 4, ARM_RETURN, 6};
    int64_t duplicate[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OO, 1, ARM_OWNER,
                           1, 1, ARM_MAKE_PAIR, 0, 0, ARM_RETURN, 1};
    int64_t borrowed[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OI, 2, ARM_BORROW, ARM_I64,
                          1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    int64_t stale[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), OO, 2, ARM_OWNER, ARM_OWNER,
                       1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CONST, ARM_I64, 3, ARM_RETURN, 2};
    int64_t raw[] = {ARM_PAIR_TRANSFER_HEADER(1, 0), WORDS, 2, ARM_OWNER, ARM_I64,
                     1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    int64_t wrong[] = {ARM_PAIR_TRANSFER_HEADER(1, 1), ARM_VOID, 2, ARM_OWNER, ARM_I64,
                       ARM_VOID, 1, IO, 1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CALL, 1, 1, 2, ARM_RETURN_VOID};
    int64_t reused[] = {ARM_PAIR_TRANSFER_HEADER(1, 1), ARM_OWNER, 2, ARM_OWNER, ARM_I64,
                        ARM_VOID, 1, OI, 1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CALL, 1, 1, 2, ARM_RETURN, 0};
    int64_t twice[] = {ARM_PAIR_TRANSFER_HEADER(1, 1), ARM_VOID, 2, ARM_OWNER, ARM_I64,
                       ARM_VOID, 2, OI, OI, 1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CALL, 1, 2, 2, 2, ARM_RETURN_VOID};
    reject("delayed", delayed, COUNT(delayed), "");
    reject("unordered", unordered, COUNT(unordered), "");
    reject("duplicate", duplicate, COUNT(duplicate), "");
    reject("borrowed", borrowed, COUNT(borrowed), "");
    reject("stale", stale, COUNT(stale), "");
    reject("raw", raw, COUNT(raw), "");
    reject("wrong,take", wrong, COUNT(wrong), "");
    reject("reused,take", reused, COUNT(reused), "");
    reject("twice,take", twice, COUNT(twice), "");
    #undef PROJECT
    #undef IO
    #undef OI
    #undef OO
}

static void invalid_borrow_pairs(void) {
    #define BI ARM_PAIR(ARM_BORROW, ARM_I64)
    #define SPLIT_BI ARM_FIELD, 0, 0, ARM_FIELD, 0, 1
    int64_t v[] = {ARM_BORROW_PAIR_HEADER(1, 0), ARM_I64, 1, BI,
                   1, 2, SPLIT_BI, ARM_RETURN, 2};
    coil_handle h = armature_compile_typed_v1("x86_64", "read", v, COUNT(v), 0);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    // Mixed FP/integer lanes in an indirect call still use one logical argument.
    int64_t fp[] = {ARM_BORROW_PAIR_HEADER(1, 1), ARM_F64, 3, ARM_I64, ARM_F64, ARM_BORROW,
                    ARM_F64, 1, ARM_PAIR(ARM_F64, ARM_BORROW),
                    1, 2, ARM_MAKE_PAIR, 1, 2, ARM_INDIRECT, 0, 1, 1, 3, ARM_RETURN, 4};
    h = armature_compile_typed_v1("x86_64", "invoke,callback", fp, COUNT(fp), 1);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    // The documented repeated borrow leaves the owner available to return.
    int64_t twice[] = {ARM_BORROW_PAIR_HEADER(1, 1), ARM_OWNER, 1, ARM_OWNER,
                       ARM_VOID, 1, ARM_PAIR(ARM_BORROW, ARM_BORROW),
                       1, 2, ARM_MAKE_PAIR, 0, 0, ARM_CALL, 1, 1, 1, ARM_RETURN, 0};
    h = armature_compile_typed_v1("x86_64", "read_twice,observe", twice, COUNT(twice), 1);
    assert(h && armature_size_v1(h) > 0);
    assert(coil_handle_release(h));
    twice[14] = ARM_OWNER; // Can't move either occurrence during the same call.
    reject("read_twice,observe", twice, COUNT(twice), "ownership mismatch at call");
    v[2] = 31;
    reject("read", v, COUNT(v), "borrowed pair");
    v[2] = 32;
    const int required[] = {ARM_FEATURE_BORROW_PAIRS, ARM_FEATURE_PAIR_TRANSFERS, ARM_FEATURE_PAIR_ARGS};
    for (int i = 0; i < COUNT(required); ++i) {
        v[3] &= ~required[i];
        reject("read", v, COUNT(v), "borrowed pair");
        v[3] |= required[i];
    }
    v[11] = ARM_I32;
    reject("read", v, COUNT(v), "borrowed pair");
    v[11] = ARM_I64;
    v[COUNT(v) - 1] = 1; // The borrow cannot escape as an integer.
    reject("read", v, COUNT(v), "ownership mismatch at return");
    int64_t result[] = {ARM_BORROW_PAIR_HEADER(1, 1), ARM_VOID, 0, BI, 0,
                        1, 0, ARM_RETURN_VOID};
    reject("read,get", result, COUNT(result), "borrowed pair");
    int64_t consume[] = {ARM_BORROW_PAIR_HEADER(1, 1), ARM_I64, 1, BI, ARM_VOID, 1, ARM_OWNER,
                         1, 3, SPLIT_BI, ARM_CALL, 1, 1, 1, ARM_RETURN, 2};
    reject("read,drop", consume, COUNT(consume), "ownership mismatch at call");
    int64_t leak[] = {ARM_BORROW_PAIR_HEADER(1, 0), ARM_VOID, 1, ARM_PAIR(ARM_BORROW, ARM_OWNER),
                      1, 2, SPLIT_BI, ARM_RETURN_VOID};
    reject("leak", leak, COUNT(leak), "unreleased owner");
    // Identical machine carriers do not turn an integer into a borrow.
    int64_t forged[] = {ARM_BORROW_PAIR_HEADER(1, 1), ARM_VOID, 2, ARM_I64, ARM_I64,
                        ARM_VOID, 1, BI, 1, 2, ARM_MAKE_PAIR, 0, 1, ARM_CALL, 1, 1, 2,
                        ARM_RETURN_VOID};
    reject("send,inspect", forged, COUNT(forged), "ownership mismatch at call");
    #undef SPLIT_BI
    #undef BI
}

static void borrowed_pair_results(void) {
    #define BI ARM_PAIR(ARM_BORROW, ARM_I64)
    // A generated wrapper can re-pack a caller-backed view from an import.
    int64_t relay[] = {
        ARM_BORROW_RESULT_HEADER(1, 1),
        BI, 2, ARM_BORROW, ARM_I64,
        BI, 2, ARM_BORROW, ARM_I64,
        1, 4, ARM_CALL, 1, 2, 0, 1, ARM_FIELD, 2, 0, ARM_FIELD, 2, 1,
              ARM_MAKE_PAIR, 3, 4, ARM_RETURN, 5,
    };
    const char *symbols = "relay,view";
    coil_handle h = armature_compile_typed_v1("x86_64", symbols, relay, COUNT(relay), 1);
    assert(h && armature_size_v1(h) > 0 && coil_handle_release(h));
    relay[2] = 32;
    reject(symbols, relay, COUNT(relay), "borrowed pair");
    relay[2] = 33;
    const int64_t required[] = {
        ARM_FEATURE_BORROW_RESULTS, ARM_FEATURE_BORROW_PAIRS, ARM_FEATURE_LOCAL_PROJECTIONS,
    };
    for (int i = 0; i < COUNT(required); ++i) {
        relay[3] &= ~required[i];
        reject(symbols, relay, COUNT(relay), "borrowed pair");
        relay[3] |= required[i];
    }
    relay[11] = ARM_OWNER;
    reject(symbols, relay, COUNT(relay), "borrowed first argument");
    relay[11] = ARM_BORROW;
    relay[18] = ARM_BORROW; // The imported projection would have two possible roots.
    reject(symbols, relay, COUNT(relay), "after the first");

    // Only the sibling is an owner. Returning it leaves the borrowed
    // second field tied to the first argument, even across an indirect call.
    int64_t mixed[] = {
        ARM_BORROW_RESULT_HEADER(1, 1),
        ARM_OWNER, 2, ARM_BORROW, ARM_I64,
        ARM_PAIR(ARM_OWNER, ARM_BORROW), 1, ARM_BORROW,
        1, 3, ARM_INDIRECT, 1, 1, 1, 0, ARM_FIELD, 2, 0, ARM_FIELD, 2, 1,
              ARM_RETURN, 3,
    };
    h = armature_compile_typed_v1("x86_64", "take,callback", mixed, COUNT(mixed), 0);
    assert(h && armature_size_v1(h) > 0 && coil_handle_release(h));
    mixed[COUNT(mixed) - 1] = 4;
    reject("take,callback", mixed, COUNT(mixed), "ownership mismatch at return");

    // A view projected from a temporary cannot use the lifetime of the
    // unrelated borrowed entry parameter, even after releasing the owner.
    int64_t escape[] = {
        ARM_BORROW_RESULT_HEADER(1, 3),
        BI, 1, ARM_BORROW, ARM_OWNER, 0, BI, 1, ARM_BORROW, ARM_VOID, 1, ARM_OWNER,
        1, 6, ARM_CALL, 1, 0, ARM_CALL, 2, 1, 1,
              ARM_FIELD, 2, 0, ARM_FIELD, 2, 1, ARM_CALL, 3, 1, 1,
              ARM_MAKE_PAIR, 3, 4, ARM_RETURN, 6,
    };
    reject("escape,make,view,drop", escape, COUNT(escape), "caller-backed");
    #undef BI
}

static void cleanup_contract(void) {
    const char *symbols = "invoke,callback,drop_ref";
    // The indirect callback borrows nothing. The caller must still
    // release its handle when the callback throws.
    int64_t v[] = {
        ARM_CLEANUP_HEADER(1, 2, 2),
        ARM_I64, 2, ARM_OWNER, ARM_I64,
        ARM_I64, 0,
        ARM_VOID, 1, ARM_OWNER,
        1, 2, ARM_INDIRECT, 1, 1, 0, ARM_CALL, 2, 1, 0, ARM_RETURN, 2,
    };
    for (int flags = 2; flags <= 3; ++flags) {
        coil_handle h = armature_compile_typed_v1("x86_64", symbols, v, COUNT(v), flags);
        assert(h && armature_size_v1(h) > 0);
        assert(coil_handle_release(h));
    }
    reject(symbols, v, COUNT(v), "unwind tables");
    v[2] = 21;
    reject_flags(symbols, v, COUNT(v), "version 1.22", 2);
    v[2] = 22;
    v[3] &= ~ARM_FEATURE_HANDLES;
    reject_flags(symbols, v, COUNT(v), "ARM_FEATURE_HANDLES", 2);
    v[3] |= ARM_FEATURE_HANDLES;
    for (int i = -1; i <= 3; ++i) {
        v[7] = i;
        if (i != 2) reject_flags(symbols, v, COUNT(v), i == 1 ? "release signature" : "imported release", 2);
    }
    v[7] = 2;
    v[16] = ARM_I64;
    reject_flags(symbols, v, COUNT(v), "release signature", 2);
    v[16] = ARM_OWNER;
    reject_flags("invoke,callback,_Unwind_Resume", v, COUNT(v), "reserved", 2);
    for (int i = 0; i < COUNT(v); ++i) reject_flags(symbols, v, i, "", 2);
    const int64_t fallible = ARM_FEATURE_TRY_OWNER | ARM_FEATURE_FAILURE;
    // Even with another local owner to clean up, a throw would leave
    // the caller holding an already released conditional argument.
    int64_t spent[] = {
        ARM_CLEANUP_HEADER(1, 2, 2),
        ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_OWNER,
        ARM_I64, 0,
        ARM_VOID, 1, ARM_OWNER,
        1, 2, ARM_CALL, 2, 1, 0, ARM_CALL, 1, 0, ARM_RETURN, 1,
    };
    spent[3] |= fallible;
    reject_flags(symbols, spent, COUNT(spent), "ARM_ON_SUCCESS", 2);

    // An unconditional transfer to the throwing callee itself is unsafe
    // even when no other owner is live at the call.
    int64_t taken[] = {
        ARM_CLEANUP_HEADER(1, 2, 2),
        ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
        ARM_OWNER, 1, ARM_OWNER,
        ARM_VOID, 1, ARM_OWNER,
        1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1,
    };
    taken[3] |= fallible;
    reject_flags(symbols, taken, COUNT(taken), "ARM_ON_SUCCESS", 2);

    int64_t reporter[] = {
        ARM_CLEANUP_HEADER(1, 2, 2),
        ARM_TRY_OWNER, 3, ARM_ON_SUCCESS, ARM_I64, ARM_I64,
        ARM_I64, 2, ARM_I64, ARM_I64,
        ARM_VOID, 1, ARM_OWNER,
        1, 2, ARM_CALL, 2, 1, 0, ARM_CHECKED, ARM_ADD, 1, 2, 555, 1, ARM_RETURN_FAILURE,
    };
    reporter[3] |= fallible | ARM_FEATURE_CHECKED;
    reject_flags(symbols, reporter, COUNT(reporter), "trap reporter", 2);
}

// Keep a private copy since the next runtime API call can replace the string.
static void worker_error(int flags, int map) {
    char expected[1024];
    const int jobs[] = {0, 1, 3, 255};
    for (int i = 0; i < COUNT(jobs); ++i) {
        int options = flags | (jobs[i] ? ARM_TYPED_JOBS(jobs[i]) : 0);
        coil_handle h = map
            ? armature_compile_typed_debug_v1("x86_64", names, group, COUNT(group), options,
                                              "11\t-1\t1\t1\tx")
            : armature_compile_typed_v1("x86_64", names, group, COUNT(group) - 1, options);
        assert(h && !armature_size_v1(h));
        const char *error = armature_error_v1(h);
        assert(error && *error && strlen(error) < sizeof(expected));
        if (!i) {
            assert(map || strstr(error, "truncated"));
            strcpy(expected, error);
        } else {
            assert(!strcmp(expected, error));
        }
        assert(coil_handle_release(h));
    }
}

// Cross a complete two-thread window and finish with a partial batch.
// Distinct call rows catch reuse of previous per-definition source maps.
static void worker_windows(void) {
    enum { N = 67 };
    int64_t input[6 + 2 * N + 8 * N] = {ARM_TYPED_HEADER(N)};
    char symbols[8 * N], rows[64 * N];
    int at = 6, name = 0, row = 0;
    for (int i = 0; i < N; ++i) {
        name += sprintf(symbols + name, "%sf%d", i ? "," : "", i);
        input[at++] = ARM_I64;
        input[at++] = 0;
    }
    for (int i = 0; i < N; ++i) {
        input[at++] = 1;
        input[at++] = 1;
        row += sprintf(rows + row, "%d\t-1\t%d\t1\tbatch.coil\n", i, 2*i + 1);
        if (i + 1 < N) {
            row += sprintf(rows + row, "%d\t%d\t%d\t2\tbatch.coil\n", i, at, 2*i + 2);
            input[at++] = ARM_CALL;
            input[at++] = i + 1;
            input[at++] = 0;
        } else {
            input[at++] = ARM_CONST;
            input[at++] = ARM_I64;
            input[at++] = 42;
        }
        input[at++] = ARM_RETURN;
        input[at++] = 0;
    }
    coil_handle a = armature_compile_typed_debug_v1("x86_64", symbols, input, at, 3, rows);
    coil_handle b = armature_compile_typed_debug_v1("x86_64", symbols, input, at,
                                                   ARM_TYPED_JOBS(2) | 3, rows);
    assert(a && b);
    int64_t size = armature_size_v1(a);
    assert(size > 0 && size == armature_size_v1(b));
    unsigned char *left = malloc(size), *right = malloc(size);
    assert(left && right);
    assert(armature_copy_v1(a, left, size) == size);
    assert(armature_copy_v1(b, right, size) == size);
    assert(!memcmp(left, right, size));
    free(left);
    free(right);
    assert(coil_handle_release(a) && coil_handle_release(b));
}

static void invalid_workers(void) {
    for (int flags = 0; flags <= 3; ++flags) {
        worker_error(flags, 0);
        worker_error(flags, 1);
    }
    // The worker budget must not grant raw memory access or absorb reserved bits.
    reject_flags(memory_names, memory, COUNT(memory), "ARM_ALLOW_MEMORY", ARM_TYPED_JOBS(4));
    reject_flags(names, group, COUNT(group), "flags", ARM_TYPED_JOBS(3) | (1 << 15));
    reject_flags(names, group, COUNT(group), "flags", ARM_TYPED_JOBS(3) | (1 << 24));
}

static void invalid(coil_runtime *runtime) {
    worker_windows();
    invalid_workers();
    invalid_managed_pairs();
    invalid_pair_transfers();
    invalid_borrow_pairs();
    borrowed_pair_results();
    cleanup_contract();
    invalid_select();
    invalid_variadic_reporter();
    invalid_checked();
    invalid_failure();
    invalid_fallible();
    invalid_handles();
    invalid_projections();
    invalid_local_projections();
    invalid_slots();
    invalid_memory();
    invalid_moves();
    invalid_switches();
    invalid_wide();
    reject("x", NULL, 1, "nonempty");
    reject("x", group, COUNT(group), "function count");
    reject("a,a,b,c,d,e,f,g,h,i,j", group, COUNT(group), "duplicate");
    int64_t tiny[] = {ARM_TYPED_HEADER(1), ARM_F32, 1, ARM_F32, 1, 0, ARM_RETURN, 0};
    for (int64_t i = 0; i < COUNT(tiny); ++i) reject("x", tiny, i, "");
    int64_t m[] = {ARM_VECTOR_VALUES_HEADER(1, 0), ARM_I64, 2, ARM_I64, ARM_I64,
                   1, 5, ARM_JOIN128, 0, 1, ARM_REINTERPRET, ARM_VI32X4, 2,
                   ARM_MAP, ARM_I32X4, 2, 3, 3, 1, ARM_ADD, 0, 1, 2,
                   ARM_REINTERPRET, ARM_I128, 4, ARM_WORD128, 5, 0, ARM_RETURN, 6};
    coil_handle pure = armature_compile_typed_v1("x86_64", "twice", m, COUNT(m), 0);
    assert(pure && armature_size_v1(pure) && coil_handle_release(pure));
    m[2] = 18;
    reject("x", m, COUNT(m), "version 1.19");
    m[2] = 19;
    m[3] &= ~ARM_FEATURE_VECTOR_VALUES;
    reject("x", m, COUNT(m), "ARM_FEATURE_VECTOR_VALUES");
    m[3] |= ARM_FEATURE_VECTOR_VALUES;
    m[7] = ARM_VI32X4;
    reject("x", m, COUNT(m), "vector result");
    m[7] = ARM_I64;
    m[10] = ARM_VI32X4;
    reject("x", m, COUNT(m), "vector parameter");
    m[10] = ARM_I64;
    assert(m[17] == ARM_VI32X4 && m[20] == ARM_I32X4);
    m[17] = ARM_VI16X8;
    reject("x", m, COUNT(m), "value 4");
    m[17] = ARM_I64;
    reject("x", m, COUNT(m), "value 3");
    int64_t v[] = {ARM_VECTOR_HEADER(1, 0), BUFFER_SIG,
                   KERNEL(ARM_I64X2), 1, ARM_PERMUTE, 0, 1, 0, 2, ARM_RETURN, 3};
    reject("x", v, COUNT(v), "ARM_ALLOW_MEMORY");
    v[2] = 14;
    reject("x", v, COUNT(v), "version 1.15");
    v[2] = 15;
    v[3] &= ~ARM_FEATURE_MEMORY;
    reject("x", v, COUNT(v), "ARM_FEATURE_MEMORY");
    v[3] |= ARM_FEATURE_MEMORY;
    v[3] &= ~ARM_FEATURE_VECTORS;
    reject_flags("x", v, COUNT(v), "ARM_FEATURE_VECTORS", ARM_ALLOW_MEMORY);
    v[3] |= ARM_FEATURE_VECTORS | ARM_FEATURE_HANDLES;
    for (int i = 9; i <= 11; ++i) {
        v[i] = ARM_BORROW;
        reject_flags("x", v, COUNT(v), "received handle", ARM_ALLOW_MEMORY);
        v[i] = ARM_I64;
    }
    for (int64_t i = 0; i < COUNT(v); ++i)
        reject_flags("x", v, i, "", ARM_ALLOW_MEMORY);
    const int fields[] = {15, 16, 19, 21, 22, 23, 25};
    const int bad_values[] = {0, 1, 3, ARM_CALL, 2, 2, -1};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        int64_t saved = v[fields[i]];
        v[fields[i]] = bad_values[i];
        reject_flags("x", v, COUNT(v), "vector", ARM_ALLOW_MEMORY);
        v[fields[i]] = saved;
    }
    v[21] = ARM_FADD;
    v[24] = 2;
    reject_flags("x", v, COUNT(v), "invalid vector", ARM_ALLOW_MEMORY);
    tiny[1] = 2;
    reject("x", tiny, COUNT(tiny), "version 1.x");
    tiny[1] = 1;
    tiny[3] = INT64_C(8589934592);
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
    // Only the discarded edge has a source location. Check the callback
    // and trap independently, then merge both positions in the same block.
    int64_t dead[] = {ARM_FFI_HEADER(1, 0), ARM_I64, 1, ARM_I64, 3,
                      1, ARM_CONST, ARM_BOOL, 1, ARM_BRANCH, 1, 1, 0, 2, 1, 0,
                      0, 1, ARM_CONST, ARM_I64, 0, ARM_RETURN, 0,
                      1, ARM_I64, 2, ARM_CONST, ARM_I64, 42,
                      ARM_INDIRECT, 0, 0, 1, 1, ARM_TRAP, 1, 2};
    assert(dead[35] == ARM_INDIRECT && dead[40] == ARM_TRAP);
    const char *dead_rows[] = {"0\t35\t1\t1\tdead.coil", "0\t40\t2\t1\tdead.coil",
                               "0\t35\t1\t1\tdead.coil\n0\t40\t2\t1\tdead.coil"};
    for (int i = 0; i < COUNT(dead_rows); ++i) {
        for (int opt = 0; opt <= 1; ++opt) {
            coil_handle h = armature_compile_typed_debug_v1("x86_64", "dead", dead, COUNT(dead),
                                                           opt, dead_rows[i]);
            assert(h);
            if (opt) {
                assert(!armature_size_v1(h) && strstr(armature_error_v1(h), "no recorded source"));
            } else {
                assert(armature_size_v1(h) > 0);
            }
            assert(coil_handle_release(h));
        }
    }
    int64_t unary[] = {ARM_TYPED_HEADER(1), ARM_I32, 1, ARM_I32, 1, 1,
                       ARM_CLZ, 0, ARM_RETURN, 1};
    reject("x", unary, COUNT(unary), "feature bit");
    unary[3] = ARM_FEATURE_SCALARS;
    reject("x", unary, COUNT(unary), "version 1.1");
    unary[2] = 1;
    unary[11] = ARM_NOT;
    reject("x", unary, COUNT(unary), "invalid operand");
    unary[11] = ARM_FNEG;
    reject("x", unary, COUNT(unary), "invalid operand");
    unary[11] = ARM_TRUNC;
    reject("x", unary, COUNT(unary), "invalid operand");
    unary[11] = 53;
    reject("x", unary, COUNT(unary), "unknown instruction");
    int64_t foreign[] = {ARM_FFI_HEADER(1, 1), ARM_VOID, 1, ARM_I64, ARM_VOID, 0,
                         1, 1, ARM_INDIRECT, 0, 1, 0, ARM_RETURN_VOID};
    reject("caller", foreign, COUNT(foreign), "function count");
    reject("x,x", foreign, COUNT(foreign), "duplicate");
    foreign[2] = 1;
    reject("x,y", foreign, COUNT(foreign), "version 1.2");
    foreign[2] = 2;
    foreign[9] = ARM_VOID;
    reject("x,y", foreign, COUNT(foreign), "unknown scalar");
    foreign[9] = ARM_F64;
    reject("x,y", foreign, COUNT(foreign), "function pointer");
    foreign[9] = ARM_I64;
    foreign[16] = 2;
    reject("x,y", foreign, COUNT(foreign), "unknown callee");
    foreign[16] = 0;
    reject("x,y", foreign, COUNT(foreign), "argument count");
    foreign[16] = 1;
    foreign[18] = ARM_RETURN;
    reject("x,y", foreign, COUNT(foreign), "expected a void return");
    foreign[18] = ARM_RETURN_VOID;
    foreign[7] = ARM_I64;
    reject("x,y", foreign, COUNT(foreign), "requires a void signature");
    // A void definition with no imports and only the FFI feature.
    int64_t empty[] = {ARM_FFI_HEADER(1, 0), ARM_VOID, 0, 1, 0, ARM_RETURN_VOID};
    empty[3] = ARM_FEATURE_FFI;
    coil_handle unit = armature_compile_typed_v1("x86_64", "empty", empty, COUNT(empty), 1);
    assert(unit && armature_size_v1(unit) && coil_handle_release(unit));
    // Imports are declarations. They have neither code nor source rows.
    coil_handle mapped = armature_compile_typed_debug_v1("x86_64", ffi_names, ffi, COUNT(ffi),
                                                        0, "5\t-1\t1\t1\tx");
    assert(mapped && !armature_size_v1(mapped));
    assert(strstr(armature_error_v1(mapped), "invalid source map body"));
    assert(coil_handle_release(mapped));
    int64_t mismatch[] = {ARM_FFI_HEADER(1, 1), ARM_F64, 1, ARM_F32, ARM_F64, 1, ARM_F64,
                          1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 1};
    reject("x,helper", mismatch, COUNT(mismatch), "invalid argument 0 for helper");
    int64_t pair[] = {ARM_PAIR_HEADER(1, 0), ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_I64, ARM_F64,
                      1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    pair[2] = 2;
    reject("x", pair, COUNT(pair), "version 1.3");
    pair[2] = 3;
    pair[3] = ARM_FEATURE_FFI;
    reject("x", pair, COUNT(pair), "ARM_FEATURE_PAIRS");
    pair[3] |= ARM_FEATURE_PAIRS;
    pair[8] = ARM_I32;
    reject("x", pair, COUNT(pair), "fields must be I64 or F64");
    pair[8] = ARM_I64;
    pair[9] = ARM_I64;
    reject("x", pair, COUNT(pair), "return");
    pair[11] = 7;
    reject("x", pair, COUNT(pair), "signature result or non-entry");
    int64_t field[] = {ARM_PAIR_HEADER(1, 0), ARM_I64, 2, ARM_I64, ARM_F64,
                       1, 2, ARM_MAKE_PAIR, 0, 1, ARM_FIELD, 2, 2, ARM_RETURN, 3};
    reject("x", field, COUNT(field), "field index");
    field[18] = 0;
    field[17] = 1;
    reject("x", field, COUNT(field), "invalid operand");
    field[3] = ARM_FEATURE_FFI;
    reject("x", field, COUNT(field), "ARM_FEATURE_PAIRS");
    // With only the pair bit set there is no import-count word.
    int64_t local[] = {ARM_TYPED_HEADER(1), ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_I64, ARM_F64,
                       2, 1, ARM_MAKE_PAIR, 0, 1, ARM_JUMP, 1, 1, 2,
                       1, ARM_PAIR(ARM_I64, ARM_F64), 0, ARM_RETURN, 0};
    local[2] = 3;
    local[3] = ARM_FEATURE_PAIRS;
    coil_handle joined = armature_compile_typed_v1("x86_64", "join_pair", local, COUNT(local), 1);
    assert(joined && armature_size_v1(joined) > 0 && coil_handle_release(joined));
    local[23] = ARM_F64;
    local[24] = ARM_I64;
    reject("join_pair", local, COUNT(local), "wrong type at edge");
    int64_t by_value[] = {ARM_PAIR_ARGS_HEADER(1, 1), ARM_I64, 1, ITEM, ARM_I64, 1, ITEM,
                          1, 1, ARM_CALL, 1, 1, 0, ARM_RETURN, 2};
    // The logical call is ID 1. Its physical field IDs must stay private.
    reject("caller,callee", by_value, COUNT(by_value), "unknown terminator value 2");
    by_value[2] = 3;
    reject("caller,callee", by_value, COUNT(by_value), "version 1.4");
    by_value[2] = 4;
    by_value[3] = ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_FFI;
    reject("caller,callee", by_value, COUNT(by_value), "ARM_FEATURE_PAIRS");
    by_value[3] |= ARM_FEATURE_PAIRS;
    by_value[15] = ARM_F64;
    by_value[16] = ARM_I64;
    reject("caller,callee", by_value, COUNT(by_value), "invalid argument 0 for callee");
    int64_t narrow[] = {ARM_F32_PAIR_HEADER(1, 0), TAGGED, 2, ARM_I32, ARM_F32,
                        1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2};
    narrow[2] = 4;
    reject("x", narrow, COUNT(narrow), "version 1.5");
    narrow[2] = 5;
    narrow[3] &= ~ARM_FEATURE_F32_PAIRS;
    reject("x", narrow, COUNT(narrow), "ARM_FEATURE_F32_PAIRS");
    narrow[3] |= ARM_FEATURE_F32_PAIRS;
    narrow[9] = ARM_I32;
    reject("x", narrow, COUNT(narrow), "unsupported pair");
    narrow[9] = ARM_F32;
    narrow[19] = 3;
    reject("x", narrow, COUNT(narrow), "unknown terminator value");
    narrow[16] = -1;
    reject("x", narrow, COUNT(narrow), "invalid operand");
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

// Reuse the object runner with exactly the layout returned by the text API.
static void vector_text(const char *arch, int flags) {
    coil_handle h = armature_compile_typed_text_v1(
        arch, vector_names, vectors, COUNT(vectors), flags | ARM_ALLOW_MEMORY);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) fprintf(stderr, "%s\n", armature_error_v1(h));
    assert(n > 0 && n % 4 == 0);
    unsigned char *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    char symbols[sizeof(vector_names)];
    memcpy(symbols, vector_names, sizeof(symbols));
    puts(".text\n.balign 16");
    int64_t pos = 0, index = 0;
    int vector_op = 0;
    for (char *name = strtok(symbols, ","); name; name = strtok(NULL, ",")) {
        int64_t entry = armature_entry_offset_v1(h, index++);
        assert(entry == pos && entry % 16 == 0);
        int64_t end = armature_entry_offset_v1(h, index);
        if (end == -1) end = n;
        assert(end > pos && end <= n && end % 4 == 0);
        printf(".globl %s\n%s:\n", name, name);
        for (; pos < end; pos += 4) {
            // Both RV64 profiles use uncompressed little-endian instructions.
            vector_op |= (bytes[pos] & 127) == 0x57;
            printf(".byte %u,%u,%u,%u\n", bytes[pos], bytes[pos+1], bytes[pos+2], bytes[pos+3]);
        }
    }
    assert(pos == n && vector_op == !strcmp(arch, "riscv64+v"));
    free(bytes);
    assert(coil_handle_release(h));
}

int main(int argc, char **argv) {
    assert(argc >= 3 && argc <= 5);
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
    // The malformed streams exercise both optimization modes internally.
    // Run them once before emitting the first normal object in check-typed.sh.
    if (argc == 3 && !strcmp(argv[1], "x86_64") && !strcmp(argv[2], "0")) invalid(runtime);
    // A compatible newer minor carries the same required records.
    group[2] = 1;
    coil_handle h;
    int flags = atoi(argv[2]);
    if (argc == 5) {
        int jobs = atoi(argv[4]);
        assert(jobs >= 1 && jobs <= 255);
        flags |= ARM_TYPED_JOBS(jobs);
    }
    if (argc == 4 && !strcmp(argv[3], "vector-text")) {
        vector_text(argv[1], flags);
        assert(!coil_runtime_panicked(runtime));
        coil_runtime_free(runtime);
        return 0;
    }
    if (argc == 3 || !strcmp(argv[3], "plain")) {
        h = armature_compile_typed_v1(argv[1], names, group, COUNT(group), flags);
    } else if (!strcmp(argv[3], "managed_stack")) {
        // Two consecutive packs, with one integer register left on RV64.
        // Only the ABI planner knows how many slots each pair needs.
        int64_t input[] = {
            ARM_PAIR_TRANSFER_HEADER(1, 1),
            ARM_PAIR(ARM_OWNER, ARM_OWNER), 2, ARM_OWNER, ARM_OWNER,
            ARM_PAIR(ARM_OWNER, ARM_OWNER), 9,
            ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
            ARM_PAIR(ARM_OWNER, ARM_I64), ARM_PAIR(ARM_I64, ARM_OWNER),
            1, 13,
            ARM_CONST, ARM_I64, 1, ARM_CONST, ARM_I64, 2, ARM_CONST, ARM_I64, 3,
            ARM_CONST, ARM_I64, 4, ARM_CONST, ARM_I64, 5, ARM_CONST, ARM_I64, 6,
            ARM_CONST, ARM_I64, 7,
            ARM_MAKE_PAIR, 0, 2, ARM_MAKE_PAIR, 8, 1,
            ARM_CALL, 1, 9, 2, 3, 4, 5, 6, 7, 8, 9, 10,
            ARM_FIELD, 11, 0, ARM_FIELD, 11, 1,
            ARM_MAKE_PAIR, 12, 13, ARM_RETURN, 14,
        };
        h = armature_compile_typed_v1(argv[1], "forward_items,receive_items",
                                      input, COUNT(input), flags);
    } else if (!strcmp(argv[3], "managed_pairs")) {
        h = managed_pairs(argv[1], flags);
    } else if (!strcmp(argv[3], "pair_cleanup")) {
        // Keep the owner outside the pair ABI. Release it on normal
        // return while both words of the result are still live.
        int64_t input[] = {
            ARM_CLEANUP_HEADER(1, 2, 2),
            WORDS, 4, ARM_OWNER, ARM_I64, ARM_I64, ARM_I64,
            WORDS, 2, WORDS, ARM_I64,
            ARM_VOID, 1, ARM_OWNER,
            1, 3, ARM_MAKE_PAIR, 3, 2, ARM_CALL, 1, 2, 4, 1,
            ARM_CALL, 2, 1, 0, ARM_RETURN, 5,
        };
        input[3] |= ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS;
        h = armature_compile_typed_v1(argv[1], "pair_guard,pair_step,drop_pair_owner",
                                      input, COUNT(input), flags);
    } else if (!strcmp(argv[3], "conditional")) {
        int64_t input[] = {
            ARM_CLEANUP_HEADER(2, 2, 3),
            ARM_OWNER, 3, ARM_OWNER, ARM_OWNER, ARM_I64,
            ARM_TRY_OWNER, 3, ARM_ON_SUCCESS, ARM_OWNER, ARM_I64,
            ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_I64,
            ARM_VOID, 1, ARM_OWNER,
            // Outer returns either the replacement or the original.
            2, 1, ARM_CALL, 1, 3, 0, 1, 2, ARM_CHECK_OWNER, 1, 1, 3, 1, 1, 0,
            1, ARM_OWNER, 0, ARM_RETURN, 0,
            // Inner releases its temporary on both normal edges.
            3, 1, ARM_CALL, 2, 2, 0, 2, ARM_CHECK_OWNER, 1, 2, 3, 1, 2, 2, 0, 1,
            2, ARM_OWNER, ARM_OWNER, 1, ARM_CALL, 3, 1, 1, ARM_RETURN, 0,
            2, ARM_ON_SUCCESS, ARM_OWNER, 1, ARM_CALL, 3, 1, 1, ARM_RETURN_FAILURE,
        };
        input[3] |= ARM_FEATURE_TRY_OWNER | ARM_FEATURE_FAILURE;
        h = armature_compile_typed_v1(argv[1], "conditional_outer,conditional_inner,conditional_try,conditional_drop",
                                      input, COUNT(input), flags);
    } else if (!strcmp(argv[3], "throwing")) {
        // The inner frame takes owner 1 unconditionally, then lends it
        // to the callback. The outer frame retains owner 0 throughout.
        int64_t input[] = {
            ARM_CLEANUP_HEADER(2, 2, 3),
            ARM_I64, 3, ARM_OWNER, ARM_OWNER, ARM_I64,
            ARM_I64, 2, ARM_OWNER, ARM_I64,
            ARM_I64, 1, ARM_BORROW,
            ARM_VOID, 1, ARM_OWNER,
            1, 2, ARM_CALL, 1, 2, 1, 2, ARM_CALL, 3, 1, 0, ARM_RETURN, 3,
            1, 2, ARM_INDIRECT, 1, 2, 1, 0, ARM_CALL, 3, 1, 0, ARM_RETURN, 2,
        };
        h = armature_compile_typed_v1(argv[1], "outer,inner,callback,drop_ref", input,
                                      COUNT(input), flags);
    } else if (!strcmp(argv[3], "widths")) {
        checked_widths[3] |= ARM_FEATURE_MEMORY | ARM_FEATURE_POWER | ARM_FEATURE_BOUNDS;
        h = armature_compile_typed_v1(argv[1],
            "add32,sub32,mul32,div32,rem32,left32,right32,pow32,index32,"
            "add128,sub128,mul128,div128,rem128,left128,right128,pow128,index128,report_width",
            checked_widths, COUNT(checked_widths), flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "checked")) {
        int64_t checks[] = {ARM_BOUNDS_HEADER(4, 1),
                            ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
                            ARM_I64, 2, ARM_I64, ARM_I64,
                            ARM_F64, 3, ARM_I64, ARM_I64, ARM_F64,
                            ARM_I64, 2, ARM_I64, ARM_I64,
                            ARM_I64, 2, ARM_I64, ARM_I64,
                            1, 3, ARM_CHECKED, ARM_MUL, 0, 1, -1, -1,
                            ARM_ADD, 3, 1, ARM_INDIRECT, 2, 4, 2, 4, 0, ARM_RETURN, 5,
                            1, 1, ARM_CHECKED, ARM_SUB, 0, 1, 77, -1, ARM_TRAP, 0, 1,
                            1, 3, ARM_CHECKED, ARM_IPOW, 0, 1, 42, -1,
                            ARM_SI_F64, 3, ARM_FADD, 2, 4, ARM_RETURN, 5,
                            1, 2, ARM_CHECKED, ARM_BOUNDS, 0, 1, 42, -1,
                            ARM_ADD, 0, 2, ARM_RETURN, 3};
        checks[3] |= ARM_FEATURE_POWER;
        h = armature_compile_typed_v1(argv[1], "guarded,unused,scaled_power,twice_index,prototype",
                                      checks, COUNT(checks), flags);
    } else if (!strcmp(argv[3], "cleanup")) {
        assert(cleanup[41] == ARM_CALL && cleanup[62] == ARM_CALL && cleanup[67] == ARM_CALL);
        assert(cleanup[88] == ARM_CALL && cleanup[92] == ARM_CALL);
        assert(cleanup[103] == ARM_CALL && cleanup[107] == ARM_CALL);
        h = armature_compile_typed_debug_v1(argv[1], cleanup_names, cleanup, COUNT(cleanup),
                                           flags, "0\t41\t11\t1\tcleanup.coil\n"
                                                  "1\t62\t20\t1\tcleanup.coil\n"
                                                  "1\t67\t21\t1\tcleanup.coil\n"
                                                  "1\t88\t30\t1\tcleanup.coil\n"
                                                  "1\t92\t31\t1\tcleanup.coil\n"
                                                  "1\t103\t40\t1\tcleanup.coil\n"
                                                  "1\t107\t41\t1\tcleanup.coil\n");
    } else if (!strcmp(argv[3], "cleanup-plain")) {
        h = armature_compile_typed_v1(argv[1], cleanup_names, cleanup, COUNT(cleanup), flags);
    } else if (!strcmp(argv[3], "acquire")) {
        h = armature_compile_typed_v1(argv[1], "typed_acquire,host_open,host_close",
                                      acquire, COUNT(acquire), flags);
    } else if (!strcmp(argv[3], "fallible") || !strcmp(argv[3], "fallible-plain")) {
        fallible[3] |= ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS;
        assert(fallible[62] == ARM_CALL && fallible[102] == ARM_INDIRECT);
        if (!strcmp(argv[3], "fallible")) {
            h = armature_compile_typed_debug_v1(argv[1], fallible_names, fallible, COUNT(fallible),
                                               flags, "0\t62\t21\t4\tfallible.coil\n"
                                                      "1\t102\t33\t4\tfallible.coil\n");
        } else {
            h = armature_compile_typed_v1(argv[1], fallible_names, fallible, COUNT(fallible), flags);
        }
    } else if (!strcmp(argv[3], "handles")) {
        h = compile_handles(argv[1], flags, 1);
    } else if (!strcmp(argv[3], "handles-raw")) {
        h = compile_handles(argv[1], flags, 0);
    } else if (!strcmp(argv[3], "division")) {
        assert(division[55] == ARM_INDIRECT && division[62] == ARM_TRAP);
        h = armature_compile_typed_debug_v1(argv[1], division_symbols, division, COUNT(division),
                                           flags, "0\t55\t14\t3\tdivision.coil\n"
                                                  "0\t62\t15\t3\tdivision.coil\n");
    } else if (!strcmp(argv[3], "division-plain")) {
        h = armature_compile_typed_v1(argv[1], division_symbols, division, COUNT(division), flags);
    } else if (!strcmp(argv[3], "wide")) {
        wide[3] |= ARM_FEATURE_MEMORY;
        h = armature_compile_typed_v1(argv[1], "wide_madd,wide_extend,wide_rotate,wide_divmod,wide_high,"
                                      "s128_f32,u128_f32,s128_f64,u128_f64,"
                                      "f32_s128,f32_u128,f64_s128,f64_u128",
                                      wide, COUNT(wide), flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "wideabi")) {
        h = armature_compile_typed_v1(argv[1], "wide_wrap,wide_relay,host_wide",
                                      wide_abi, COUNT(wide_abi), flags);
    } else if (!strcmp(argv[3], "vectors")) {
        h = armature_compile_typed_v1(argv[1], vector_names,
                                      vectors, COUNT(vectors), flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "slots")) {
        assert(slots[186] == ARM_CALL);
        h = armature_compile_typed_debug_v1(argv[1], slot_names, slots, COUNT(slots),
                                           flags | ARM_ALLOW_MEMORY,
                                           "2\t186\t30\t1\tslots.coil\n");
    } else if (!strcmp(argv[3], "slots-plain")) {
        h = armature_compile_typed_v1(argv[1], slot_names, slots, COUNT(slots),
                                     flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "switch")) {
        switches[3] |= ARM_FEATURE_CHECKED;
        h = armature_compile_typed_v1(argv[1], switch_names, switches, COUNT(switches), flags);
    } else if (!strcmp(argv[3], "moves")) {
        assert(moves[77] == ARM_CALL);
        h = armature_compile_typed_debug_v1(argv[1], move_names, moves, COUNT(moves),
                                           flags | ARM_ALLOW_MEMORY,
                                           "2\t77\t27\t1\tmoves.coil\n");
    } else if (!strcmp(argv[3], "moves-plain")) {
        h = armature_compile_typed_v1(argv[1], move_names, moves, COUNT(moves),
                                     flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "memory")) {
        assert(memory[93] == ARM_CALL && memory[236] == ARM_INDIRECT);
        h = armature_compile_typed_debug_v1(argv[1], memory_names, memory, COUNT(memory),
                                           flags | ARM_ALLOW_MEMORY,
                                           "0\t93\t15\t1\tmemory.coil\n"
                                           "6\t236\t24\t1\tmemory.coil\n");
    } else if (!strcmp(argv[3], "memory-plain")) {
        h = armature_compile_typed_v1(argv[1], memory_names, memory, COUNT(memory),
                                     flags | ARM_ALLOW_MEMORY);
    } else if (!strcmp(argv[3], "compact")) {
        assert(compact[185] == ARM_INDIRECT && compact[213] == ARM_CALL &&
               compact[231] == ARM_CALL && compact[278] == ARM_INDIRECT);
        h = armature_compile_typed_debug_v1(argv[1], compact_names, compact, COUNT(compact), flags,
                                           "1\t185\t20\t1\tcompact.coil\n"
                                           "3\t213\t30\t1\tcompact.coil\n"
                                           "4\t231\t40\t1\tcompact.coil\n"
                                           "6\t278\t50\t1\tcompact.coil\n");
    } else if (!strcmp(argv[3], "compact-plain")) {
        h = armature_compile_typed_v1(argv[1], compact_names, compact, COUNT(compact), flags);
    } else if (!strcmp(argv[3], "args")) {
        assert(pair_args[188] == ARM_CALL && pair_args[193] == ARM_INDIRECT);
        assert(pair_args[293] == ARM_INDIRECT);
        h = armature_compile_typed_debug_v1(argv[1], arg_names, pair_args, COUNT(pair_args), flags,
                                           "1\t188\t10\t1\targs.coil\n"
                                           "1\t193\t11\t1\targs.coil\n"
                                           "1\t199\t12\t1\targs.coil\n"
                                           "6\t293\t13\t1\targs.coil\n");
    } else if (!strcmp(argv[3], "args-plain")) {
        h = armature_compile_typed_v1(argv[1], arg_names, pair_args, COUNT(pair_args), flags);
    } else if (!strcmp(argv[3], "pairs")) {
        h = armature_compile_typed_v1(argv[1], pair_names, pairs, COUNT(pairs), flags);
    } else if (!strcmp(argv[3], "ffi")) {
        assert(ffi[65] == ARM_CALL && ffi[72] == ARM_INDIRECT);
        assert(ffi[84] == ARM_CALL && ffi[88] == ARM_INDIRECT);
        h = armature_compile_typed_debug_v1(argv[1], ffi_names, ffi, COUNT(ffi), flags,
                                           "0\t65\t9\t1\tffi.coil\n"
                                           "0\t72\t10\t1\tffi.coil\n"
                                           "1\t84\t12\t1\tffi.coil\n"
                                           "1\t88\t13\t1\tffi.coil\n");
    } else if (!strcmp(argv[3], "ffi-plain")) {
        h = armature_compile_typed_v1(argv[1], ffi_names, ffi, COUNT(ffi), flags);
    } else if (!strcmp(argv[3], "select")) {
        int64_t pick[] = {
            ARM_SELECT_HEADER(4),
            ARM_F32, 3, ARM_I32, ARM_F32, ARM_F32,
            ARM_BOOL, 3, ARM_BOOL, ARM_BOOL, ARM_BOOL,
            ARM_I32, 3, ARM_I32, ARM_I32, ARM_I32,
            ARM_I64, 5, ARM_BOOL, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
            1, 1, ARM_SELECT, 0, 1, 2, ARM_RETURN, 3,
            1, 1, ARM_SELECT, 0, 1, 2, ARM_RETURN, 3,
            1, 1, ARM_SELECT, 0, 1, 2, ARM_RETURN, 3,
            1, 6, ARM_JOIN128, 1, 2, ARM_JOIN128, 3, 4, ARM_SELECT, 0, 5, 6,
            ARM_WORD128, 7, 0, ARM_WORD128, 7, 1, ARM_XOR, 8, 9, ARM_RETURN, 10,
        };
        pick[3] |= ARM_FEATURE_I128;
        h = armature_compile_typed_v1(argv[1], "pick_float,pick_flag,pick_word,pick_both",
                                      pick, COUNT(pick), flags);
    } else if (!strcmp(argv[3], "scalars")) {
        h = armature_compile_typed_v1(argv[1], scalar_names + 1, scalars, COUNT(scalars), flags);
    } else {
        assert(!strcmp(argv[3], "debug"));
        h = armature_compile_typed_debug_v1(argv[1], names, group, COUNT(group), flags, locations);
    }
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
