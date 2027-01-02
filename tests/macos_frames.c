// Register frame tables where the unwinder offers no lookup by address, as
// before macOS 14. Ordinary frames still work. On Apple Silicon a table with
// a personality routine must fail, because landing in its code would crash.
#include "../runtime/macos_jit.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// The loader finds these definitions before those of the system.
#ifdef NO_LOOKUP
// The system lacks the functions.
void *dlsym(void *handle, const char *name) {
    (void)handle, (void)name;
    return 0;
}
#else
// The system refuses the callback.
int __unw_add_find_dynamic_unwind_sections(void *find);
int __unw_add_find_dynamic_unwind_sections(void *find) {
    (void)find;
    return -1;
}
#endif

static _Alignas(8) uint8_t plain[72], guarded[80];

static void word(uint8_t *out, uint32_t value) { memcpy(out, &value, sizeof value); }

// One CIE, one FDE for a 16-byte function and the terminator.
static void build(uint8_t *table, const char *augmentation, const uint8_t *data, uint8_t size, uint32_t cie) {
    uint8_t *p = table + 8;
    word(table, cie - 4);
    *p++ = 1;
    p = (uint8_t *)stpcpy((char *)p, augmentation) + 1;
    *p++ = 1;
    *p++ = 0x78; // data alignment -8
    *p++ = 30;   // return address
    *p++ = size;
    memcpy(p, data, size);
    uint8_t *fde = table + cie;
    word(fde, 28);
    word(fde + 4, cie + 4);
    word(fde + 8, (uint32_t)((uintptr_t)table - (uintptr_t)(fde + 8)));
    word(fde + 12, 16);
    fde[16] = size > 1 ? 4 : 0;
}

int main(void) {
    static const uint8_t address[] = {0x1b}, handler[] = {0x1b, 8, 0, 0, 0, 0x1b, 0x1b};
    build(plain, "zR", address, sizeof address, 24);
    build(guarded, "zPLR", handler, sizeof handler, 32);
    int64_t result = armature_jit_register_frames((intptr_t)plain);
    int64_t removed = armature_jit_deregister_frames((intptr_t)plain);
    if (result || removed) {
        fprintf(stderr, "ordinary frames: %lld, %lld\n", (long long)result, (long long)removed);
        return 1;
    }
    result = armature_jit_register_frames((intptr_t)guarded);
#if defined(__aarch64__)
    int64_t expected = -ENOTSUP;
#else
    int64_t expected = 0;
#endif
    if (result != expected || (!result && armature_jit_deregister_frames((intptr_t)guarded))) {
        fprintf(stderr, "frames with a personality routine: %lld\n", (long long)result);
        return 1;
    }
    puts("frame tables without a lookup passed");
}
