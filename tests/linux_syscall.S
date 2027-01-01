// syscall(number, ...) without a C library. Errors come back negative.
.globl syscall
syscall:
#if defined(__riscv) && __riscv_xlen == 64
    mv a7, a0
    mv a0, a1
    mv a1, a2
    mv a2, a3
    mv a3, a4
    mv a4, a5
    mv a5, a6
    ecall
    ret
#elif defined(__x86_64__)
    mov %rdi, %rax
    mov %rsi, %rdi
    mov %rdx, %rsi
    mov %rcx, %rdx
    mov %r8, %r10
    mov %r9, %r8
    mov 8(%rsp), %r9
    syscall
    ret
#else
#error Unsupported test target
#endif
