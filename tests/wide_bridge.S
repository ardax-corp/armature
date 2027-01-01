// Adapt Coil's private context register to the public object ABI.
.text
.macro bridge symbol, destination
.globl \symbol
\symbol:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp \destination
.endm
#ifdef WEIGHT3
bridge WEIGHT3, weight3
bridge MIX4, mix4
bridge FLAG16, flag16
#elif defined(APPEND_AT)
bridge APPEND_AT, append_at
bridge APPEND_FIELD, append_field
bridge APPEND_PAIR_AT, append_pair_at
#elif defined(WEIGHT_AT)
bridge WEIGHT_AT, weight_at
bridge CHANGE_AT, change_at
bridge FLAG_AT, flag_at
bridge MARK_AT, mark_at
bridge CHANGE_FIELD, change_field
#elif defined(BUILD3)
bridge BUILD3, build3
bridge BUILD16, build16
bridge BUILD_TWICE, build_twice
bridge COLLECT3, collect3
#elif defined(MAKE3)
bridge MAKE3, make3
bridge MAKE16, make16
bridge EMPTY3, empty3
#else
bridge APPEND3, append3
bridge REPLACE3, replace3
bridge APPEND16, append16
bridge REPLACE16, replace16
bridge COPY4, copy4
bridge EXPAND, expand
#endif

.globl queue_cleanup
queue_cleanup:
.globl panic
panic:
    ud2
.section .note.GNU-stack,"",@progbits
