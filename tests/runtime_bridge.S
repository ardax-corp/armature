// Test only. Coil's x86-64 AOT bodies receive the context in R15.
// Shift the ordinary arguments right by one and tail-call the adapter.
.text
.globl CHOOSE
CHOOSE:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::choose_text"
.globl SIGN
SIGN:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::sign_text"
.globl OWN
OWN:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::sign_text$own"
.section .note.GNU-stack,"",@progbits
