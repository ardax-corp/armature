// Adapt Coil's private context register to the public object ABI.
.text
.macro bridge symbol, destination
.globl \symbol
\symbol:
    mov %r8, %r9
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
#elif defined(TEXT_AT)
bridge TEXT_AT, text_at
bridge NUMBER_AT, number_at
bridge APPEND_TEXT, append_text
bridge REPLACE_TEXT, replace_text
bridge APPEND_ALIAS, append_alias
bridge FIRST_OF_TWO, first_of_two
bridge LAST_OF_TWO, last_of_two
bridge VALUE_OF_TWO, value_of_two
bridge PUSH16, push16
bridge TAIL16, tail16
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
#elif defined(PUSH_ROW)
bridge PUSH_ROW, push_row
bridge SET_ROW, set_row
bridge GET_ROW, get_row
bridge PUSH_FIELD, push_field
bridge SET_FIELD, set_field
#elif defined(FILL)
bridge FILL, fill
#elif defined(SET_PAIR)
bridge SET_PAIR, set_pair
bridge SET_TWICE, set_twice
#elif defined(SET_ROW)
bridge SET_ROW, set_row
bridge SET_FIELD, set_field
#elif defined(BUILD_TEXT)
bridge BUILD_TEXT, build_text
bridge BUILD_ALIAS, build_alias
bridge BUILD16, build16
bridge EMPTY_TEXT, empty_text
bridge MAKE_OBJECTS, make_objects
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
