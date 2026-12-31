// Split a flat image into ELF sections without any assembler relocations.
.section .image_code,"ax"
.incbin IMAGE_FILE, 0, RO
.section .image_const,"a"
.incbin IMAGE_FILE, RO, RW - RO
.section .image_data,"aw"
.incbin IMAGE_FILE, RW

.text
#if defined(__x86_64__)
.globl _start
_start:
    call main
    mov %eax, %edi
    mov $60, %eax
    syscall
#else
#include "linux_start.S"
#endif
