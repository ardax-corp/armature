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
#ifndef ONLY_PANIC
array_body COORDINATE, coordinate, products
array_body ORDINATE, ordinate, products
array_body ENABLED, enabled, products
array_body POINT_SUM, point_sum, products
array_body ACTIVE_OR, active_or, products
array_body ELEMENT, element, products
array_body WIDTH, width, products
array_body ORIGIN, origin, products
array_body EXTEND, extend, products
array_body ADD_FLOAT, add_float, products
array_body ADD_FLAG, add_flag, products
array_body PICK, pick, products
array_body FILL, fill, products
array_body SET_X, set_x, products
array_body SET_Y, set_y, products
array_body SET_ACTIVE, set_active, products
array_body SET_ORIGIN_X, set_origin_x, products
array_body SET_ORIGIN, set_origin, products
#endif
#endif
#ifndef ONLY_PANIC
.macro three_args symbol, target, module=writes
.globl \symbol
\symbol:
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "\module::\target"
.endm
// The F64 argument of sample stays in XMM0.
three_args BUNDLE, bundle, construct
array_body BUNDLE_NUMBER, bundle_number, construct
array_body BUNDLE_FIRST, bundle_first, construct
array_body BUNDLE_LAST, bundle_last, construct
array_body BUNDLE_VALUE, bundle_value, construct
array_body BUNDLE_X, bundle_x, construct
array_body BUNDLE_CHOOSE, bundle_choose, construct
array_body PAIR_CHILD, pair_child, construct
array_body PAIR_CHOOSE, pair_choose, construct
array_body SAME_EVENT, same_event, construct
array_body CONTAINS_EVENT, contains_event, construct
array_body OVERLAP, overlap, construct
array_body ACTIVE_TOTAL, active_total, construct
array_body ANY_POSITIVE, any_positive, construct
array_body ADD_ROW, add_row, lanes
three_args SET_ROW, set_row, lanes
array_body ADD_PAIRS, add_pairs, lanes
three_args ROW_VALUE, row_value, lanes
three_args CLEAR_ENTRY, clear_entry, lanes
three_args CHANGE_PAIR, change_pair, lanes
array_body CLEAR_OPTION, clear_option, lanes
.globl FILL_ENTRY
FILL_ENTRY:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "lanes::fill_entry"
array_body COLLECT_OPTIONS, collect_options, lanes
array_body COLLECT_ADJUSTED, collect_adjusted, lanes
array_body GATHER_CHOICES, gather_choices, lanes
array_body GATHER_MIXED, gather_mixed, lanes
three_args MATCHES_MIXED, matches_mixed, lanes
array_body SELECT_CHOICES, select_choices, lanes
array_body COLLECT_PAIRS, collect_pairs, lanes
array_body MAYBE_PAIRS, maybe_pairs, lanes
three_args SAVE_PAIRS, save_pairs, lanes
three_args SAVE_OPTIONS, save_options, lanes
array_body BUILD_LINE, build_line, lanes
three_args SAVE_LINE, save_line, lanes
three_args SAVE_TABLE, save_table, lanes
three_args REFRESH_TABLE, refresh_table, lanes
three_args MATCHES_CHOICE, matches_choice, lanes
three_args UPDATE_MATCHES, update_matches, lanes
three_args CLEAR_CELL, clear_cell, lanes
three_args RESET_TABLE, reset_table, lanes
three_args SCHEDULE, schedule, lanes
array_body BUILD_PAIRS, build_pairs, lanes
array_body MAKE_PAIRS, make_pairs, lanes
array_body MAKE_OPTIONS, make_options, lanes
three_args APPEND_PAIR, append_pair, lanes
three_args REPLACE_PAIR, replace_pair, lanes
array_body CHOICE_OR, choice_or, lanes
array_body SUM_PAIR, sum_pair, lanes
array_body WEIGHTED, weighted, lanes
array_body FRACTION, fraction, lanes
array_body SUM_HEADS, sum_heads, construct
array_body HAS_PAYLOAD, has_payload, construct
array_body SAME_TEXT, same_text, construct
array_body DIFFERENT_TEXT, different_text, construct
array_body SAMPLE, sample, construct
array_body EMPTY, empty, construct
array_body READING, reading, construct
array_body SAVED, saved, construct
array_body IS_EMPTY, is_empty, construct
array_body READING_VALUE, reading_value, construct
array_body READING_FLOAT, reading_float, construct
array_body SAVED_X, saved_x, construct
array_body SAVED_VALUE, saved_value, construct
array_body OPTIONAL_X, optional_x, construct
array_body OPTIONAL_VALUE, optional_value, construct
array_body OPTIONAL_EMPTY, optional_empty, construct
array_body MAYBE_SAMPLE, maybe_sample, construct
array_body RESULT_X, result_x, construct
array_body RESULT_ERROR, result_error, construct
three_args OUTCOME, outcome, construct
array_body STATUS, status, construct
array_body OWN_OPTION, optional_value$own, construct
array_body OWN_ERROR, result_error$own, construct
array_body OWN_MAYBE, maybe_sample$own, construct
three_args OWN_OUTCOME, outcome$own, construct
array_body OWN_STATUS, status$own, construct
.macro four_args symbol, target, module
.globl \symbol
\symbol:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "\module::\target"
.endm
three_args CHILD_REF, child, child
three_args CHILD_VALUE, value, child
four_args MAYBE_CHILD, maybe_child, child
four_args MAYBE_CHILD_OWN, maybe_child$own, child
four_args SUCCESS_CHILD, success_child, child
four_args SUCCESS_CHILD_OWN, success_child$own, child
four_args ERROR_CHILD, error_child, child
four_args ERROR_CHILD_OWN, error_child$own, child
four_args PICKED_VALUE, picked_value, forward
four_args PICKED_FAILURE, picked_failure, forward
four_args PICKED_SUCCESS, picked_success, forward
four_args PICKED_VALUE_OWN, picked_value$own, forward
four_args PICKED_FAILURE_OWN, picked_failure$own, forward
four_args PICKED_SUCCESS_OWN, picked_success$own, forward
three_args PICKED_X, picked_x, forward
three_args FAILURE_X, failure_x, forward
three_args SUCCESS_X, success_x, forward
three_args PICKED_EMPTY, picked_empty, forward
three_args PICKED_ERROR, picked_error, forward
three_args CHOOSE_OPTION, choose_option, forward
three_args CHOOSE_RESULT, choose_result, forward
three_args TAKE_OPTION, pick_option$own, forward
three_args TAKE_RESULT, pick_result$own, forward
array_body PAIR, pair, construct
three_args RECORD, record, construct
three_args APPEND_POINT, append_point, products
three_args WRITE_INT, write_int
three_args WRITE_FLOAT, write_float
three_args WRITE_BOOL, write_bool
three_args WRITE_BYTE, write_byte
three_args SWAP, swap
three_args WRITE_TEXT, write_text, text_rows
three_args REPLACE, replace$own, nested
three_args CELL, cell, elements
three_args ADJACENT, adjacent, elements
three_args ACROSS, across, elements
three_args HEAD_OR, head_or, elements
three_args PICK_COLUMN, pick_column, elements
three_args PROBE_ROW, probe_row, elements
three_args PARITY, parity, reduce
array_body PRODUCT_FLOAT, product_float, reduce
array_body PRODUCT_SINGLE, product_single, reduce
array_body ADVANCE, advance_counter, context_slots
array_body SWAP_SCALE, swap_scale, context_slots
array_body FLIP_FLAG, flip_flag, context_slots
array_body MAX_FIRST_INT, max_first_int, extrema
// The extra integer move is unused for floating seeds in XMM0.
array_body MIN_LAST_FLOAT, min_last_float, extrema
array_body MAX_LAST_SINGLE, max_last_single, extrema
.globl SUM_SINGLE
SUM_SINGLE:
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "reduce::sum_single"
// The floating seed stays in XMM0 while the context precedes the handle.
.globl SUM_FLOAT
SUM_FLOAT:
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "reduce::sum_float"
.globl TOTAL
TOTAL:
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "reduce::total"
array_body LAST_CELL, last_cell, elements
three_args NAME_AT, name_at, elements
array_body SIZE_ROW, size_row, elements
array_body READ_TEXT, read_text, elements
array_body READ_ROW, read_row, elements
array_body BATCH, batch, buffers
array_body BUILD_BUFFERS, build_buffers, buffers
three_args SHIFTED, shifted, buffers
three_args SHIFTED_BYTES, shifted_bytes, buffers
three_args SHIFTED_FLAGS, shifted_flags, buffers
three_args SHIFTED_DOUBLES, shifted_doubles, buffers
three_args SHIFTED_SINGLES, shifted_singles, buffers
array_body PREPEND_NUMBERS, prepend_numbers, buffers
array_body PREPEND_OWN, prepend_rows$own, buffers
array_body BUILD_ROWS, build_rows$own, buffers
array_body WORKSPACE, workspace$own, buffers
array_body FILL_BUFFERS, fill_buffers, buffers
array_body PACK_BUFFERS, pack_buffers, buffers
array_body ENCODE_WORDS, encode_words, buffers
array_body INDEX_BUFFERS, index_buffers, buffers
array_body REPEAT_BUFFER, repeat_buffer, buffers
three_args ALTERNATE, alternate, buffers
array_body INDEX_OWN, index_buffers$own, buffers
array_body REPEAT_OWN, repeat_buffer$own, buffers
three_args ALTERNATE_OWN, alternate$own, buffers
three_args CHOOSE_BATCH, choose_batch, buffers
three_args LAST_BATCH, last_batch, buffers
.globl SELECT_BATCH
SELECT_BATCH:
    mov %rcx, %r8
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %r15, %rdi
    jmp "buffers::select_batch"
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
