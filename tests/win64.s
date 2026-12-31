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

# typed_many supplies six by-value vectors, including four stack pointers.
# Mutate every private copy and the entire home area. A repeated address,
# misalignment, or an alias of the home area must fail the check.
.globl overwrite_vectors
overwrite_vectors:
    leaq 8(%rsp), %rax
    testq $15, %rax
    jnz bad_stack
    pxor %xmm0, %xmm0
    movaps %xmm0, 8(%rsp)
    movaps %xmm0, 24(%rsp)
    movaps (%rcx), %xmm1
    movaps %xmm0, (%rcx)
    addps (%r9), %xmm1
    movaps %xmm0, (%r9)
    .irp slot, 40, 48, 56, 64
    movq \slot(%rsp), %rdx
    addps (%rdx), %xmm1
    movaps %xmm0, (%rdx)
    .endr
    movaps %xmm1, %xmm0
    retq
