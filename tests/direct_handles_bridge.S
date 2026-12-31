// Test-only bridge from Coil's private x86-64 Linux entry ABI.
// Save the fixture's single active context before entering ordinary C ABI code.
.text
.macro wrap symbol, target
.globl \symbol
\symbol:
    mov %r15, direct_context(%rip)
    jmp "\target"
.endm
wrap RELAY, relay_handle
wrap PICK, pick_handle
wrap LENGTH, handle_length
wrap FITS, handle_fits
wrap TAKE, pick_items$own
.section .note.GNU-stack,"",@progbits
