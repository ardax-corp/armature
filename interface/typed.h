#ifndef ARMATURE_TYPED_H
#define ARMATURE_TYPED_H

/* Experimental standalone input for armature_compile_typed_v1.
 * All entries, including counts and opcodes, occupy one host int64_t.
 * Include the generated armature.h for the API and handle definitions. */
#include <stdint.h>

/* Typed compilation flags only. The thread budget includes the caller.
 * Use 1..255, or zero for the default streaming path. */
#define ARM_TYPED_JOBS(n) ((int64_t)(n) * INT64_C(65536))
#define ARM_TYPED_HEADER(count) 0x41524d54, 1, 0, 0, 0, (count)

/* Require v1.1 scalar operations. Older readers reject the feature bit. */
#define ARM_FEATURE_SCALARS 1
#define ARM_SCALAR_HEADER(count) 0x41524d54, 1, 1, ARM_FEATURE_SCALARS, 0, (count)

/* v1.2 adds fixed C signatures. Names and signatures list definitions first. */
#define ARM_FEATURE_FFI 2
#define ARM_FFI_HEADER(defs, imports) \
    0x41524d54, 1, 2, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI), 0, (defs), (imports)

/* v1.3 adds two-field results and block values in declaration order. */
#define ARM_FEATURE_PAIRS 4
#define ARM_PAIR_HEADER(defs, imports) \
    0x41524d54, 1, 3, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS), \
    0, (defs), (imports)
#define ARM_PAIR(first, second) 7, (first), (second)

/* v1.4 allows ARM_PAIR in fixed C argument lists. */
#define ARM_FEATURE_PAIR_ARGS 8
#define ARM_PAIR_ARGS_HEADER(defs, imports) \
    0x41524d54, 1, 4, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                      ARM_FEATURE_PAIR_ARGS), 0, (defs), (imports)

/* v1.5 adds F32/F32, I32/F32 and F32/I32 to ARM_PAIR. */
#define ARM_FEATURE_F32_PAIRS 16
#define ARM_F32_PAIR_HEADER(defs, imports) \
    0x41524d54, 1, 5, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                      ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_F32_PAIRS), 0, (defs), (imports)

/* v1.6 requires both the producer feature and a host compile flag. */
#define ARM_ALLOW_MEMORY 4
#define ARM_FEATURE_MEMORY 32
#define ARM_MEMORY_HEADER(defs, imports) \
    0x41524d54, 1, 6, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                      ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_F32_PAIRS | ARM_FEATURE_MEMORY), \
    0, (defs), (imports)

/* v1.7 adds fixed local storage to the memory extension. */
#define ARM_FEATURE_SLOTS 64
#define ARM_SLOT_HEADER(defs, imports) \
    0x41524d54, 1, 7, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                      ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_F32_PAIRS | ARM_FEATURE_MEMORY | \
                      ARM_FEATURE_SLOTS), 0, (defs), (imports)

/* v1.8 opaque handles. No memory permission or object layout required. */
#define ARM_FEATURE_HANDLES 128
#define ARM_HANDLE_HEADER(defs, imports) \
    0x41524d54, 1, 8, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES), \
    0, (defs), (imports)
/* v1.9: a nonzero result commits conditional transfers. */
#define ARM_FEATURE_TRY_OWNER 256
#define ARM_TRY_HEADER(defs, imports) \
    0x41524d54, 1, 9, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                      ARM_FEATURE_TRY_OWNER), 0, (defs), (imports)
/* v1.10: generated functions can also return conditional owners. */
#define ARM_FEATURE_FAILURE 512
#define ARM_FAILURE_HEADER(defs, imports) \
    0x41524d54, 1, 10, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_TRY_OWNER | ARM_FEATURE_FAILURE), 0, (defs), (imports)
/* v1.11 explicit checked signed I64 operations, with optional FFI reporter. */
#define ARM_FEATURE_CHECKED 1024
#define ARM_CHECKED_HEADER(defs, imports) \
    0x41524d54, 1, 11, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_CHECKED), \
    0, (defs), (imports)
/* v1.12 adds ARM_IPOW as an operation inside ARM_CHECKED only. */
#define ARM_FEATURE_POWER 2048
#define ARM_POWER_HEADER(defs, imports) \
    0x41524d54, 1, 12, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_CHECKED | \
                       ARM_FEATURE_POWER), 0, (defs), (imports)
#define ARM_IPOW 100
/* v1.13 checked unsigned index < length. Returns the original I64 index. */
#define ARM_FEATURE_BOUNDS 4096
#define ARM_BOUNDS_HEADER(defs, imports) \
    0x41524d54, 1, 13, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_CHECKED | \
                       ARM_FEATURE_BOUNDS), 0, (defs), (imports)
#define ARM_BOUNDS 101

/* v1.14 allows ARM_BORROW results on imports rooted in a caller borrow. */
#define ARM_FEATURE_PROJECTIONS 8192
#define ARM_PROJECTION_HEADER(defs, imports) \
    0x41524d54, 1, 14, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                        ARM_FEATURE_PROJECTIONS), 0, (defs), (imports)
/* v1.15 fixed 16-byte buffer kernels, with host ARM_ALLOW_MEMORY. */
#define ARM_FEATURE_VECTORS 16384
#define ARM_VECTOR_HEADER(defs, imports) \
    0x41524d54, 1, 15, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_MEMORY | \
                       ARM_FEATURE_VECTORS), 0, (defs), (imports)
enum arm_shape {
    ARM_I8X16 = 1, ARM_I16X8, ARM_I32X4, ARM_I64X2, ARM_F32X4, ARM_F64X2
};
#define ARM_PERMUTE 103 /* kernel step only: source, one index per output lane */

/* v1.16: a single integer, distinct from ARM_PAIR(ARM_I64, ARM_I64). */
#define ARM_FEATURE_I128 32768
#define ARM_I128_HEADER(defs, imports) \
    0x41524d54, 1, 16, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_I128), \
    0, (defs), (imports)
#define ARM_I128 12

/* v1.17: truncate toward zero, clamp overflow, map NaNs to zero. */
#define ARM_FEATURE_SAT128 65536
#define ARM_SAT128_HEADER(defs, imports) \
    0x41524d54, 1, 17, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_I128 | \
                        ARM_FEATURE_SAT128), 0, (defs), (imports)

/* v1.18: ARM_CHECKED on matching I32, I64 or I128 operands.
 * Add ARM_FEATURE_POWER or ARM_FEATURE_BOUNDS for the optional checks. */
#define ARM_FEATURE_CHECKED_WIDTHS 131072
#define ARM_CHECKED_WIDTHS_HEADER(defs, imports) \
    0x41524d54, 1, 18, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_CHECKED | \
                        ARM_FEATURE_CHECKED_WIDTHS | ARM_FEATURE_I128), 0, (defs), (imports)

/* v1.19: internal vector snapshots. No buffer or memory permission needed.
 * For explicit loads and stores add ARM_FEATURE_MEMORY and ARM_ALLOW_MEMORY. */
#define ARM_FEATURE_VECTOR_VALUES 262144
#define ARM_VECTOR_VALUES_HEADER(defs, imports) \
    0x41524d54, 1, 19, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_I128 | \
                        ARM_FEATURE_VECTOR_VALUES), 0, (defs), (imports)
/* v1.20: overlap-safe byte move. Requires ARM_ALLOW_MEMORY. */
#define ARM_FEATURE_MOVE 524288
#define ARM_MOVE_HEADER(defs, imports) \
    0x41524d54, 1, 20, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_MEMORY | \
                        ARM_FEATURE_MOVE), 0, (defs), (imports)
/* v1.21: signed and unsigned integer switch terminators. */
#define ARM_FEATURE_SWITCH 1048576
#define ARM_SWITCH_HEADER(defs, imports) \
    0x41524d54, 1, 21, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_SWITCH), \
    0, (defs), (imports)
/* v1.22: owner cleanup on Linux and Windows. Requires compile flag 2 (unwind tables).
 * release is the absolute symbol index of a nonthrowing void(owner) import. */
#define ARM_FEATURE_CLEANUP 2097152
#define ARM_CLEANUP_HEADER(defs, imports, release) \
    0x41524d54, 1, 22, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_CLEANUP), 0, (defs), (imports), (release)

/* v1.23: an import can return ARM_PAIR with one or two ARM_OWNER fields.
 * Follow the call immediately with ARM_FIELD 0 then ARM_FIELD 1. */
#define ARM_FEATURE_MANAGED_PAIRS 4194304
#define ARM_MANAGED_PAIR_HEADER(defs, imports) \
    0x41524d54, 1, 23, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_PAIRS | ARM_FEATURE_MANAGED_PAIRS), 0, (defs), (imports)

/* v1.24: generated pair results and by-value managed pair arguments.
 * Project entry parameters in declaration order. Pack owners with
 * ARM_MAKE_PAIR immediately before transferring them by call or return. */
#define ARM_FEATURE_PAIR_TRANSFERS 8388608
#define ARM_PAIR_TRANSFER_HEADER(defs, imports) \
    0x41524d54, 1, 24, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_MANAGED_PAIRS | \
                       ARM_FEATURE_PAIR_TRANSFERS), 0, (defs), (imports)

/* v1.25: release live owners on a failed ARM_CHECKED before the
 * reporter or hard trap. Add the power/bounds/width bits as needed. */
#define ARM_FEATURE_GUARD_CLEANUP 16777216
#define ARM_GUARD_CLEANUP_HEADER(defs, imports, release) \
    0x41524d54, 1, 25, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_CLEANUP | ARM_FEATURE_CHECKED | ARM_FEATURE_GUARD_CLEANUP), \
    0, (defs), (imports), (release)

/* v1.26 selects one of two already evaluated values. */
#define ARM_FEATURE_SELECT 33554432
#define ARM_SELECT_HEADER(defs) \
    0x41524d54, 1, 26, (ARM_FEATURE_SCALARS | ARM_FEATURE_SELECT), 0, (defs)

/* v1.27: a variadic import signature lists only its fixed prefix.
 * Promote unnamed arguments to I32, I64 or F64 before the call. */
#define ARM_FEATURE_VARIADIC 67108864
#define ARM_VARIADIC_HEADER(defs, imports) \
    0x41524d54, 1, 27, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_VARIADIC), \
    0, (defs), (imports)

/* v1.28: ARM_CHECKED can return (site, reason) from an I64 pair
 * function. Construct (value, 0) explicitly on success. */
#define ARM_FEATURE_GUARD_STATUS 134217728
#define ARM_GUARD_STATUS (-2)
#define ARM_GUARD_STATUS_HEADER(defs, imports) \
    0x41524d54, 1, 28, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                       ARM_FEATURE_CHECKED | ARM_FEATURE_GUARD_STATUS), 0, (defs), (imports)

/* v1.29: return (low, reason) unchanged on nonzero reason.
 * On success ARM_PROPAGATE yields the I64 low word. */
#define ARM_FEATURE_PROPAGATE 268435456
#define ARM_PROPAGATE_HEADER(defs, imports) \
    0x41524d54, 1, 29, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | \
                       ARM_FEATURE_CHECKED | ARM_FEATURE_GUARD_STATUS | ARM_FEATURE_PROPAGATE), \
    0, (defs), (imports)

/* v1.30: definitions may return a borrow rooted in their first borrow.
 * A projection rooted in an owner stays in the block and expires on move. */
#define ARM_FEATURE_LOCAL_PROJECTIONS 536870912
#define ARM_LOCAL_PROJECTION_HEADER(defs, imports) \
    0x41524d54, 1, 30, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_PROJECTIONS | ARM_FEATURE_LOCAL_PROJECTIONS), 0, (defs), (imports)

/* v1.31: scalar variadic calls in groups with handle ownership checks. */
#define ARM_MANAGED_VARIADIC_HEADER(defs, imports) \
    0x41524d54, 1, 31, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_VARIADIC), 0, (defs), (imports)

/* v1.32: a pair parameter may borrow either word for the duration of a call. */
#define ARM_FEATURE_BORROW_PAIRS 1073741824
#define ARM_BORROW_PAIR_HEADER(defs, imports) \
    0x41524d54, 1, 32, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_MANAGED_PAIRS | \
                       ARM_FEATURE_PAIR_TRANSFERS | ARM_FEATURE_BORROW_PAIRS), 0, (defs), (imports)

/* v1.33: borrowed result fields are projections of the first argument.
 * Remaining arguments must be scalar. Extract both fields immediately. */
#define ARM_FEATURE_BORROW_RESULTS 2147483648LL
#define ARM_BORROW_RESULT_HEADER(defs, imports) \
    0x41524d54, 1, 33, (ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | \
                       ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_MANAGED_PAIRS | \
                       ARM_FEATURE_PAIR_TRANSFERS | ARM_FEATURE_BORROW_PAIRS | \
                       ARM_FEATURE_PROJECTIONS | ARM_FEATURE_LOCAL_PROJECTIONS | \
                       ARM_FEATURE_BORROW_RESULTS), 0, (defs), (imports)

/* v1.34: object and image output with ARM_ALLOW_MEMORY. Append a positive
 * word count and that many raw words per table, then the signatures.
 * List table symbols after functions. This header has no imports. */
#define ARM_FEATURE_TABLES 4294967296LL
#define ARM_TABLE_HEADER(defs, tables) \
    0x41524d54, 1, 34, (ARM_FEATURE_SCALARS | ARM_FEATURE_MEMORY | ARM_FEATURE_TABLES), \
    0, (defs), (tables)

enum arm_vector_type {
    ARM_VI8X16 = 13, ARM_VI16X8, ARM_VI32X4, ARM_VI64X2, ARM_VF32X4, ARM_VF64X2
};

enum arm_handle {
    ARM_OWNER = 8, ARM_BORROW = 9,
    ARM_TRY_OWNER = 10, /* imports, plus definitions with ARM_FEATURE_FAILURE */
    ARM_ON_SUCCESS = 11 /* conditional parameter of an ARM_TRY_OWNER function */
};

enum arm_scalar {
    ARM_BOOL = 1, ARM_I32, ARM_I64, ARM_F32, ARM_F64, ARM_VOID /* signature result only */
};
enum arm_instruction {
    ARM_CONST = 1, ARM_CALL, ARM_PROMOTE, ARM_DEMOTE,
    ARM_INDIRECT = 5, /* pointer ID, signature index, argument count, IDs */
    ARM_MAKE_PAIR = 6, ARM_FIELD = 7,
    ARM_SELECT = 8, /* condition ID, true ID, false ID */
    ARM_VARIADIC = 9, /* -1 or pointer ID, import index, total argument count, all IDs */
    ARM_FADD = 10, ARM_FSUB, ARM_FMUL, ARM_FDIV, ARM_FEQ, ARM_FLT,
    ARM_ADD = 20, ARM_SUB, ARM_MUL, ARM_EQ, ARM_SLT,
    /* ARM_FEATURE_SCALARS */
    ARM_AND = 25,
    ARM_OR = 26,
    ARM_XOR = 27,
    ARM_NE = 28,
    ARM_ULT = 29,
    ARM_SLE = 30,
    ARM_ULE = 31,
    ARM_SGT = 32,
    ARM_UGT = 33,
    ARM_SGE = 34,
    ARM_UGE = 35,
    ARM_SHL = 36,
    ARM_ASHR = 37,
    ARM_LSHR = 38,
    ARM_ROTL = 39,
    ARM_ROTR = 40,
    ARM_SDIV = 41,
    ARM_UDIV = 42,
    ARM_SREM = 43,
    ARM_UREM = 44,
    ARM_SMUL_HIGH = 45,
    ARM_UMUL_HIGH = 46,
    ARM_FNE = 47,
    ARM_FLE = 48,
    ARM_FGT = 49,
    ARM_FGE = 50,
    ARM_FORD = 51,
    ARM_FUNO = 52,
    ARM_BSWAP = 60,
    ARM_CLZ = 61,
    ARM_CTZ = 62,
    ARM_POPCNT = 63,
    ARM_NOT = 64,
    ARM_FNEG = 65,
    ARM_FABS = 66,
    ARM_SQRT = 67,
    ARM_TRUNC = 68,
    ARM_SEXT = 69,
    ARM_ZEXT = 70,
    ARM_TO_BOOL = 71,
    ARM_BOOL_I32 = 72,
    ARM_BITCAST = 73,
    ARM_SI_F32 = 74,
    ARM_UI_F32 = 75,
    ARM_SI_F64 = 76,
    ARM_UI_F64 = 77,
    ARM_SAT_I32 = 78,
    ARM_SAT_U32 = 79,
    ARM_SAT_I64 = 80,
    ARM_SAT_U64 = 81,
    /* ARM_FEATURE_MEMORY. Loads take type, address ID, signed byte offset.
     * Stores take address ID, signed byte offset, value ID. */
    ARM_LOAD = 90, ARM_STORE = 91,
    ARM_LOAD_S8 = 92, ARM_LOAD_U8 = 93,
    ARM_LOAD_S16 = 94, ARM_LOAD_U16 = 95,
    ARM_STORE8 = 96, ARM_STORE16 = 97,
    ARM_CHECKED = 99, /* binary opcode, lhs, rhs, literal site, reporter index, -1 or ARM_GUARD_STATUS */
    ARM_WIDE_CONST = 104, /* literal low word, literal high word */
    ARM_JOIN128 = 105, /* low I64 ID, high I64 ID */
    ARM_WORD128 = 106, /* I128 ID, literal word index (0 low or 1 high) */
    ARM_SEXT128 = 107, ARM_ZEXT128 = 108, /* I32 or I64 ID */
    ARM_SAT_I128 = 109, ARM_SAT_U128 = 110, /* F32 or F64 ID */
    ARM_MAP = 111, /* shape, input count, vector IDs, step count, steps, output */
    ARM_REINTERPRET = 112, /* destination type, source ID */
    ARM_PROPAGATE = 114, /* I64 low and reason IDs in an I64 pair function. */
    ARM_TABLE = 115, /* zero-based table index. Returns a read-only I64 address. */
    ARM_MOVE = 113, /* I64 dst, src, signed count IDs. Returns I64 zero. */
    ARM_VECTOR = 102, /* shape, buffer count, dst, sources..., step count, steps..., output */
    ARM_SLOT = 98, /* byte count, alignment (8 or 16). Returns an I64 address. */
};
enum arm_terminator {
    ARM_RETURN = 1, ARM_JUMP, ARM_BRANCH, ARM_TRAP, ARM_RETURN_VOID,
    ARM_CHECK_OWNER, /* immediately after a fallible call: success edge, failure edge */
    ARM_RETURN_FAILURE, /* no operands, restores the conditional inputs */
    /* selector ID, case count, fallback edge, then (literal key, edge) per case */
    ARM_SWITCH = 8, ARM_SWITCH_U = 9
};
#endif
