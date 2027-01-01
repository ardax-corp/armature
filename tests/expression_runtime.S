// Test-only bridge. Move each toolkit argument one register to the right
// to pass Coil's R15 runtime context as the first System V argument.
.bss
.Lbuilt: .byte 0
.Levaluated: .byte 0
#ifdef REGION_WORDS
.Lheap: .byte 0
#endif
.text
// System V passes a hidden pointer for the 24-byte result. Coil expects
// the two child handles and the tag in registers.
.macro tree_constructor entry, target, marker, region
.globl \entry
.type \entry,@function
\entry:
    .cfi_startproc
    movb $1, \marker(%rip)
#ifdef BUILD_WORDS
    sub $24, %rsp
    .cfi_adjust_cfa_offset 24
    .if \region
    mov %rdi, (%rsp)
    call begin_tree_region
    mov (%rsp), %rdx
    .else
    mov %rdi, %rdx
    .endif
    mov %r15, %rsi
    mov %rsp, %rdi
    call \target
    mov (%rsp), %rax
    mov 8(%rsp), %rcx
    mov 16(%rsp), %rdx
    add $24, %rsp
    .cfi_adjust_cfa_offset -24
    ret
#else
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp \target
#endif
    .cfi_endproc
.size \entry, .-\entry
.endm

#ifdef REGION_WORDS
tree_constructor BUILD_BODY, CONSTRUCTOR, .Lbuilt, 1
tree_constructor HEAP_BODY, bottom_up$words, .Lheap, 0
#else
tree_constructor BUILD_BODY, CONSTRUCTOR, .Lbuilt, 0
#endif

.globl EVAL_BODY
.type EVAL_BODY,@function
EVAL_BODY:
    movb $1, .Levaluated(%rip)
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp READER
.size EVAL_BODY, .-EVAL_BODY

// A matching checksum alone would also accept the unmodified benchmark.
.Lcheck_entries:
#ifdef REGION_WORDS
    cmpb $1, .Lheap(%rip)
    jne report_panic
#endif
    cmpb $1, .Lbuilt(%rip)
    jne report_panic
    cmpb $1, .Levaluated(%rip)
    jne report_panic
    ret

.globl report_panic
.globl queue_cleanup
report_panic:
queue_cleanup:
    jmp abort@PLT

.section .fini_array,"aw"
.quad .Lcheck_entries
.section .note.GNU-stack,"",@progbits
