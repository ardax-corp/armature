/* Freestanding caller and callees for the Unicorn check. */
typedef unsigned long long U;
#define ARGS U a, double p, U b, U c, U d, U e, U f, U g, U h, U i, U j, double q
extern U guarded(U, U);
extern double relay(ARGS);
extern const unsigned char *get_marker(void);

#ifdef NATIVE_SEH
#include "../runtime/windows_jit.h"
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#define TEST_EXCEPTION 0xe0123456u
#endif

U adjust(U a, U b) {
#ifdef NATIVE_SEH
    if (!b) RaiseException(TEST_EXCEPTION, 0, 0, NULL);
#endif
    return a * 3 + b;
}
volatile U released;
void release_owner(U owner) { released = owner; }
/* Linked only to inspect the scope table. Windows supplies this at runtime. */
#ifndef NATIVE_SEH
void __C_specific_handler(void) {}
#endif

double mix(ARGS) {
    return p + 2*q + a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h + 9*i + 10*j;
}
U run(U a, U b) {
    double value = relay(1, 0.25, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0.5);
    if (value != 386.25 || *get_marker() != 37) return 0;
    U result = guarded(a, b);
    return released == 0 ? result : 0;
}

#ifdef NATIVE_SEH
typedef U (*guard_fn)(U, U);
static void check_unwind(guard_fn fn) {
    released = 0;
    assert(fn(7, 5) == 33 && !released);
    __try {
        fn(0x45678, 0);
        assert(0);
    } __except (GetExceptionCode() == TEST_EXCEPTION
                ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        assert(released == 0x45678);
    }
}

int main(void) {
    assert(armature_jit_machine() == 0xaa64);
    assert(run(7, 5) == 33);
    check_unwind(guarded);

    FILE *f = fopen("target/windows-arm64.bin", "rb");
    unsigned h[7];
    assert(f && fread(h, sizeof h, 1, f) == 1 && h[6] == 0xaa64);
    assert(fseek(f, h[0], SEEK_CUR) == 0);
    int64_t base = armature_jit_reserve(h[1]);
    assert(base > 0);
    size_t n = fread((void *)base, 1, h[1], f);
    assert(n >= h[4] + 32 && !ferror(f));
    fclose(f);
    U *slots = (U *)(base + h[2]);
    assert(slots[0] == 0x30000000 && slots[1] == 0x30000010 && slots[2] == 0x30000020);
    slots[0] = (U)adjust;
    slots[1] = (U)release_owner;
    slots[2] = (U)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "__C_specific_handler");
    assert(slots[2]);
    assert(!armature_jit_publish(base, h[2], h[3], h[1]));
    assert(!armature_jit_register_frames(base + h[4]));
    DWORD64 image;
    assert(RtlLookupFunctionEntry(base + h[5], &image, NULL) && image == (DWORD64)base);
    check_unwind((guard_fn)(base + h[5]));
    assert(!armature_jit_deregister_frames(base + h[4]));
    assert(!armature_jit_release(base, h[1]));
    puts("Windows ARM64 static and dynamic exception cleanup passed");
    return 0;
}
#endif
