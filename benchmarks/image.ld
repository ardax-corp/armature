/* One flat image at a fixed address, like those of benchmarks/costs.coil. */
ENTRY(run)
SECTIONS {
    . = 0x40000000 + placement;
    .image : { *(.text .text.*) *(.rodata .rodata.*) *(.srodata .srodata.*) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note .note.*) *(.riscv.attributes) }
}
