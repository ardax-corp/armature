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
.macro array_body symbol, target
.globl \symbol
\symbol:
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "samples::\target"
.endm
#ifdef TEMPORARY
.globl READ_INT
READ_INT:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "temporary::lookup_int"
#else
array_body READ_INT, read_int
#endif
#ifndef ONLY_PANIC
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
