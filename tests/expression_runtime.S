// Test-only bridge. Move each toolkit argument one register to the right
// to pass Coil's R15 runtime context as the first System V argument.
.bss
.Lbuilt: .byte 0
.Levaluated: .byte 0
.text
.globl BUILD_BODY
.type BUILD_BODY,@function
BUILD_BODY:
    .cfi_startproc
    movb $1, .Lbuilt(%rip)
#ifdef BUILD_WORDS
    // System V returns a 24-byte struct via a hidden first argument.
    // The toolkit expects the two owned children and the tag in registers.
    sub $24, %rsp
    .cfi_adjust_cfa_offset 24
    mov %rdi, %rdx
    mov %r15, %rsi
    mov %rsp, %rdi
    call CONSTRUCTOR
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
    jmp CONSTRUCTOR
#endif
    .cfi_endproc
.size BUILD_BODY, .-BUILD_BODY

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
