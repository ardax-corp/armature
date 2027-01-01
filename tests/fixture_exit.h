// Exit from a trap reporter without returning to the hardware trap.
// Cross-target fixtures link only the freestanding Linux startup code.
#ifndef ARMATURE_FIXTURE_EXIT_H
#define ARMATURE_FIXTURE_EXIT_H

#if defined(__x86_64__)
#include <stdlib.h>
#define finish _Exit
#else
extern _Noreturn void finish(int);
#if defined(__aarch64__)
__asm__(".text\n.globl finish\nfinish:\nmov x8,#93\nsvc #0\n");
#elif defined(__riscv)
__asm__(".text\n.globl finish\nfinish:\nli a7,93\necall\n");
#endif
#endif

#endif
