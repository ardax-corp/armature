// Test only. Coil's x86-64 AOT bodies receive the context in R15.
// Shift the ordinary arguments right by one and tail-call the adapter.
.text
#ifndef ONLY_PANIC
.globl CHOOSE
CHOOSE:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::choose_text"
.globl SIGN
SIGN:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::sign_text"
.globl OWN
OWN:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "retained::sign_text$own"
#endif
.macro array_body symbol, target, module=samples
.globl \symbol
\symbol:
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "\module::\target"
.endm
#ifdef TEMPORARY
.globl READ_INT
READ_INT:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp TEMPORARY
#else
array_body READ_INT, read_int
#endif
#ifndef ONLY_PANIC
.macro writer symbol, target
.globl \symbol
\symbol:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "writes::\target"
.endm
writer WRITE_INT, write_int
writer WRITE_FLOAT, write_float
writer WRITE_BOOL, write_bool
writer WRITE_BYTE, write_byte
writer SWAP, swap
.globl WRITE_TEXT
WRITE_TEXT:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "text_rows::write_text"
.globl REPLACE
REPLACE:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "nested::replace$own"
array_body READ_TEXT, read_text, elements
array_body READ_ROW, read_row, elements
array_body NUMBERS, numbers
array_body FLAGS, flags
array_body OCTETS, octets
array_body FITS, fits
array_body READ_FLOAT, read_float
array_body READ_BOOL, read_bool
array_body READ_BYTE, read_byte
.globl SIZE
SIZE:
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "samples::size"

// Both floating arguments remain in XMM0 and XMM1.
.globl DOUBLES
DOUBLES:
    mov %r15, %rdi
    jmp "samples::doubles"
#endif
.section .note.GNU-stack,"",@progbits
