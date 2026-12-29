// Test-only bridge for pick$own(left, right, i, a, b).
.text
.globl PICK
PICK:
    mov %r8, %r9
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "pick$own"
.section .note.GNU-stack,"",@progbits
