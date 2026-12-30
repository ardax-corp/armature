// Test-only bridge for five-word owning functions.
.text
.globl PICK
PICK:
    mov %r8, %r9
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
#ifdef WRITE
    jmp "assign$own"
#elif defined(POWER)
    jmp "powered$own"
#elif defined(ARITHMETIC)
    jmp "ratio$own"
#else
    jmp "pick$own"
#endif
.section .note.GNU-stack,"",@progbits
