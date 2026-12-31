/* Compile with armature_compile_typed_debug_v1. See docs/handoff.md. */
#include "typed.h"

static const char division_symbols[] = "checked_divide,report_type";
static int64_t division[] = {
    ARM_FFI_HEADER(1, 1),
    ARM_I64, 5, ARM_I64, ARM_I64, ARM_I64, ARM_I64, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_I64, ARM_I64,
    3,
    // Check denominator != 0. Carry only the inputs needed on each path.
    2, ARM_CONST, ARM_I64, 0, ARM_NE, 1, 5,
    ARM_BRANCH, 6, 1, 2, 0, 1, 2, 3, 2, 3, 4,
    // Return the unsigned quotient.
    2, ARM_I64, ARM_I64, 1, ARM_UDIV, 0, 1, ARM_RETURN, 2,
    // Parameters are callback, context and site. Reason 7 means divide by zero.
    3, ARM_I64, ARM_I64, ARM_I64, 2, ARM_CONST, ARM_I64, 7,
    ARM_INDIRECT, 0, 1, 3, 1, 3, 2,
    ARM_TRAP, 3, 2
};
