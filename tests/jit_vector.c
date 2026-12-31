// Run only under QEMU configured explicitly for V 1.0 by check-jit-image.sh.
// Vector-control prctl emulation is optional. The probe is tested separately.
#include "linux_jit.h"
#include <assert.h>
#include <stdio.h>

typedef uint32_t *(*Subtract)(uint32_t *, const uint32_t *, const uint32_t *);

int main(void) {
    const int64_t page = armature_jit_page();
    assert(page == 4096 && armature_jit_machine() == 243);
    int64_t base = armature_jit_reserve(page);
    assert(base > 0);
    unsigned char *code = (unsigned char *)(uintptr_t)base;
    assert(fread(code, 1, page, stdin) == (size_t)page);
    assert(getchar() == EOF && !ferror(stdin));
    int vector = 0;
    for (int i = 0; i < page; i += 4) vector |= (code[i] & 127) == 0x57;
    assert(vector && armature_jit_publish(base, page, page, page) == 0);
    Subtract subtract = (Subtract)(uintptr_t)base;
    uint32_t x[] = {0, 3, 9, 17}, y[] = {1, 4, 5, 3, 2, 6};
    assert(subtract(y + 1, x, y + 1) == y + 1);
    assert(y[0] == 1 && y[1] == UINT32_MAX - 3 && y[2] == UINT32_MAX - 1);
    assert(y[3] == 6 && y[4] == 15 && y[5] == 6);
    assert(armature_jit_release(base, page) == 0);
    return 0;
}
