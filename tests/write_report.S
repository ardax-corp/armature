// Linux write(1, record, 24). No libc dependency on cross-test targets.
.text
.globl write_report
write_report:
#if defined(__x86_64__)
    mov %rdi, %rsi
    mov $1, %edi
    mov $24, %edx
    mov $1, %eax
    syscall
    ret
    .section .note.GNU-stack,"",@progbits
#elif defined(__aarch64__)
    mov x1, x0
    mov x0, #1
    mov x2, #24
    mov x8, #64
    svc #0
    ret
#elif defined(__riscv) && __riscv_xlen == 64
    mv a1, a0
    li a0, 1
    li a2, 24
    li a7, 64
    ecall
    ret
#else
#error Unsupported test target
#endif
