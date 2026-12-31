// The package startup calls the private main implementation with its
// runtime context in R15. The replacement C driver takes it in RDI.
.text
.globl BINARY_MAIN
.type BINARY_MAIN,@function
BINARY_MAIN:
    mov %r15, %rdi
    jmp binary_driver
.size BINARY_MAIN, .-BINARY_MAIN
.section .note.GNU-stack,"",@progbits
