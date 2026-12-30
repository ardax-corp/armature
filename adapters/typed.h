#ifndef ARMATURE_TYPED_H
#define ARMATURE_TYPED_H

/* Experimental standalone input for armature_compile_typed_v1.
 * All entries, including counts and opcodes, occupy one host int64_t.
 * Include the generated armature.h for the API and handle definitions. */
#include <stdint.h>
#define ARM_TYPED_HEADER(count) 0x41524d54, 1, 0, 0, 0, (count)

enum arm_scalar {
    ARM_BOOL = 1, ARM_I32, ARM_I64, ARM_F32, ARM_F64
};
enum arm_instruction {
    ARM_CONST = 1, ARM_CALL, ARM_PROMOTE, ARM_DEMOTE,
    ARM_FADD = 10, ARM_FSUB, ARM_FMUL, ARM_FDIV, ARM_FEQ, ARM_FLT,
    ARM_ADD = 20, ARM_SUB, ARM_MUL, ARM_EQ, ARM_SLT
};
enum arm_terminator {
    ARM_RETURN = 1, ARM_JUMP, ARM_BRANCH, ARM_TRAP
};
#endif
