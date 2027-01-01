// Adapt Coil's private context register to the public object ABI.
.text
.macro bridge symbol, destination
.globl \symbol
\symbol:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp \destination
.endm
bridge WEIGHT3, weight3
bridge MIX4, mix4
bridge FLAG16, flag16

.globl panic
panic:
    ud2
.section .note.GNU-stack,"",@progbits
