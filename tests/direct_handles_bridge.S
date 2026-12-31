// Test-only bridge from Coil's private x86-64 Linux entry ABI.
// Save the fixture's single active context before entering ordinary C ABI code.
.text
.macro wrap symbol, target
.globl \symbol
\symbol:
    mov %r15, direct_context(%rip)
    jmp "\target"
.endm
#ifdef GUARDS
wrap GUARD_ADD, guard_add
wrap GUARD_SUB, guard_sub
wrap GUARD_DIV, guard_div
wrap GUARD_REM, guard_rem
wrap GUARD_LEFT, guard_left
wrap GUARD_RIGHT, guard_right
wrap GUARD_MUL, guard_mul
wrap GUARD_SUM_MUL, guard_sum_mul
wrap GUARD_DIV_REM, guard_div_rem
wrap GUARD_REM_ADD, guard_rem_add
wrap GUARD_SHIFTS, guard_shifts
wrap GUARD_EARLY, guard_early
wrap GUARD_NESTED, guard_nested
wrap GUARD_PIPELINE, guard_pipeline
wrap GUARD_ROUTE, guard_route
wrap GUARD_PREDICATE, guard_predicate
wrap GUARD_POW, guard_pow
wrap GUARD_POW_ADD, guard_pow_add
#elif defined(LIVE)
wrap LIVE_AT, live_at
wrap LIVE_TWICE, live_twice
wrap LIVE_JOIN, live_join
#elif defined(RETURNED)
wrap RETURNED_SIZE, returned_size
wrap RETURNED_AT, returned_at
wrap RETURNED_FIRST, returned_first
#elif defined(REPLACE_ROW)
wrap TAKE_ROW, replace$own
#elif defined(KEEP_TEXT)
wrap PUT_TEXT, write_text
#elif defined(OWNED)
wrap OWN_CHOOSE, choose_row
wrap OWN_MIXED, mixed_row
wrap OWN_MEASURE, measure
wrap OWN_DOUBLE, pick_double
wrap OWN_FLAG, pick_flag
#elif defined(ELEMENTS)
wrap EL_READ_TEXT, read_text
wrap EL_READ_ROW, read_row
wrap EL_CELL, cell
wrap EL_SIZE_ROW, size_row
wrap EL_DEEP, deep
wrap EL_NAME_AT, name_at
wrap EL_ADJACENT, adjacent
wrap EL_LAST_CELL, last_cell
wrap EL_ACROSS, across
wrap EL_HEAD_OR, head_or
wrap EL_PICK_COLUMN, pick_column
wrap EL_PROBE_ROW, probe_row
#elif defined(WRITES)
wrap WRITE_INT, write_int
wrap WRITE_FLOAT, write_float
wrap WRITE_BOOL, write_bool
wrap WRITE_BYTE, write_byte
wrap SWAP, swap
#elif defined(READS)
wrap READ_INT, read_int
wrap READ_FLOAT, read_float
wrap READ_BOOL, read_bool
wrap READ_BYTE, read_byte
wrap READ_PAIR, read_pair
#elif defined(ARRAYS)
wrap INTS, int_array
wrap DOUBLES, double_array
wrap FLAGS, bool_array
wrap BYTES, byte_array
wrap CHOOSE, choose_array
wrap EMPTY, empty_array
wrap SINGLES, single_array
#else
wrap RELAY, relay_handle
wrap PICK, pick_handle
wrap LENGTH, handle_length
wrap FITS, handle_fits
wrap TAKE, pick_items$own
wrap COMBINED, combined_length
#endif
.section .note.GNU-stack,"",@progbits
