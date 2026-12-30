// Freestanding Linux test entry. Exit with the status returned by main().
.globl _start
_start:
#if defined(__aarch64__)
    bl main
    mov x8, #93
    svc #0
#elif defined(__riscv) && __riscv_xlen == 64
    call main
    li a7, 93
    ecall
#else
#error Unsupported cross-test target
#endif
