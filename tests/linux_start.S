// Freestanding Linux test entry. Exit with the status returned by main().
.globl _start
_start:
#if defined(__aarch64__)
    ldr x0, [sp]
    add x1, sp, #8
    bl main
    mov x8, #93
    svc #0
#elif defined(__riscv) && __riscv_xlen == 64
    ld a0, 0(sp)
    addi a1, sp, 8
    call main
    li a7, 93
    ecall
#elif defined(__x86_64__)
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    and $-16, %rsp
    call main
    mov %eax, %edi
    mov $60, %eax
    syscall
#else
#error Unsupported cross-test target
#endif
