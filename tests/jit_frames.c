#include "linux_frames.h"

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Query libgcc's actual index, including the last FDE in a registered table. */
struct dwarf_eh_bases {
    void *tbase, *dbase, *func;
};
extern const void *_Unwind_Find_FDE(const void *, struct dwarf_eh_bases *);

#if defined(__x86_64__)
#define RA 16
#define INITIAL 0x0c, 7, 8, 0x90, 1
#elif defined(__aarch64__)
#define RA 30
#define INITIAL 0x0c, 31, 0
#elif defined(__riscv) && __riscv_xlen == 64
#define RA 1
#define INITIAL 0x0c, 2, 0
#else
#error Unsupported JIT frame test target
#endif

/* Use adjacent synthetic PC ranges outside all linked executable code.
 * The two 24-byte FDEs use the same zR CIE and PC-relative sdata4 encoding
 * as Armature's ELF writer. The final four bytes are the zero terminator. */
static _Alignas(8) unsigned char image[32 + 24 + 2*24 + 4] = {0};

static void word(unsigned char *at, int32_t value) {
    memcpy(at, &value, sizeof value);
}

static void check(int registered) {
    struct dwarf_eh_bases bases;
    for (int i = 0; i < 32; ++i) {
        const void *fde = _Unwind_Find_FDE(image + i, &bases);
        if (registered) {
            assert(fde == image + 32 + 24 + (i / 16)*24);
            assert(bases.func == image + (i / 16)*16);
        } else {
            assert(fde == NULL);
        }
    }
    assert(_Unwind_Find_FDE(image + 32, &bases) == NULL);
}

int main(void) {
    static const unsigned char cie[24] = {
        20, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 1, 0x78, RA, 1, 0x1b, INITIAL
    };
    unsigned char *frames = image + 32;
    memcpy(frames, cie, sizeof cie);
    for (int i = 0; i < 2; ++i) {
        unsigned char *fde = frames + 24 + i*24;
        word(fde, 20);
        word(fde + 4, (int32_t)(fde + 4 - frames));
        word(fde + 8, (int32_t)((image + i*16) - (fde + 8)));
        word(fde + 12, 16);
    }
    int64_t address = (int64_t)(uintptr_t)frames;
    assert(armature_jit_register_frames(0) == -EINVAL);
    assert(armature_jit_deregister_frames(-4) == -EINVAL);
    assert(armature_jit_register_frames(address + 1) == -EINVAL);
    assert(armature_jit_deregister_frames(address + 2) == -EINVAL);
    check(0);
    for (int i = 0; i < 2; ++i) {
        assert(armature_jit_register_frames(address) == 0);
        check(1);
        assert(armature_jit_deregister_frames(address) == 0);
        check(0);
    }
    puts("Linux JIT frame registration passed");
    return 0;
}
