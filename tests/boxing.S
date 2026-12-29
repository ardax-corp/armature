// Freestanding RV64 Linux entry for QEMU or hardware. Check both halves
// with FMV.X.D, since FMV.X.W would hide an incorrectly boxed result.
.text
.globl _start
_start:
    call run_floating
    bnez a0, .Lexit

    li t0, 0x3f800000
    fmv.w.x fa0, t0
    li t0, 0x40000000
    fmv.w.x fa1, t0
    call ratio
    fmv.x.d t0, fa0
    li t1, 0xffffffff3f000000
    li a0, 201
    bne t0, t1, .Lexit

    li t0, 0x3ff0000000000000
    fmv.d.x fa0, t0
    call demote
    fmv.x.d t0, fa0
    li t1, 0xffffffff3f800000
    li a0, 202
    bne t0, t1, .Lexit

    addi sp, sp, -16
    addi a0, sp, 4
    call payload
    addi sp, sp, 16
    fmv.x.d t0, fa0
    li t1, 0xffffffff7fc12345
    li a0, 203
    bne t0, t1, .Lexit
    call run_records
    bnez a0, .Lexit

    la a0, pair_words
    li t0, 0x7fc1234580000000
    sd t0, 248(a0)
    call reverse_words
    fmv.x.d t0, fa0
    li t1, 0xffffffff80000000
    li a0, 204
    bne t0, t1, .Lexit
    fmv.x.d t0, fa1
    li t1, 0xffffffff7fc12345
    li a0, 205
    bne t0, t1, .Lexit
    li a0, 0
.Lexit:
    li a7, 93
    ecall

.bss
.balign 8
pair_words:
    .zero 256
