# Verify alignment and overwrite every byte of the caller-provided home area.
.text
.globl adjust_value
adjust_value:
    leaq 8(%rsp), %rax
    testq $15, %rax
    jnz bad_stack
    movq $-1, 8(%rsp)
    movq $-2, 16(%rsp)
    movq $-3, 24(%rsp)
    movq $-4, 32(%rsp)
    leaq (%rcx,%rcx,2), %rax
    xorq $13, %rdx
    addq %rdx, %rax
    retq
bad_stack:
    ud2
