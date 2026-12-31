// Test-only bridge from the x86-64 Coil context register to the C ABI.
// Record entry so a link that still uses Coil's original body cannot pass.
.bss
.local entered
entered: .byte 0
.text
.globl TREE_BODY
TREE_BODY:
    movb $1, entered(%rip)
    // Shift up to three integer arguments to make room for the context.
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp TRAVERSAL

.globl report_panic
report_panic:
    ud2

check_entered:
    cmpb $1, entered(%rip)
    jne report_panic
    ret
.section .fini_array,"aw"
.quad check_entered
.section .note.GNU-stack,"",@progbits
