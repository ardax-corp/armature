// Test-only bridge from Coil's private x86-64 Linux entry ABI.
// Save the fixture's single active context before entering ordinary C ABI code.
.text
.macro wrap symbol, target
.globl \symbol
\symbol:
    mov %r15, direct_context(%rip)
    jmp "\target"
.endm
#ifdef ARRAYS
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
#endif
.section .note.GNU-stack,"",@progbits
