// Native Windows integration for the cross-compiled AMD64 COFF fixtures.
#include <windows.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

typedef uint64_t (*binary)(uint64_t, uint64_t);

typedef double (*callback)(int, double, uint64_t, double, float, bool);
typedef double (*mixed)(callback, double, int, double, float, uint64_t, bool);
static mixed generated;
static DWORD64 parent;

static void step(CONTEXT *ctx, DWORD64 expected) {
    DWORD64 image = 0, establisher = 0;
    PVOID handler = NULL;
    PRUNTIME_FUNCTION record = RtlLookupFunctionEntry(ctx->Rip, &image, NULL);
    assert(record && image + record->BeginAddress == expected);
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx->Rip, record, ctx,
                     &handler, &establisher, NULL);
}

// Walk a live C -> Armature -> C stack using Windows' own unwind tables.
__declspec(noinline) static double capture(int a, double b, uint64_t c,
                                          double d, float e, bool f) {
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    step(&ctx, (DWORD64)&capture);
    DWORD64 frame = ctx.Rbp;
    assert(frame >= ctx.Rsp + 48);
    step(&ctx, (DWORD64)generated);
    assert(ctx.Rsp == frame + 16);
    DWORD64 image = 0;
    PRUNTIME_FUNCTION record = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
    assert(record && image + record->BeginAddress == parent);
    return 8.25;
}

__declspec(noinline) static void walk(void) {
    parent = (DWORD64)&walk;
    double result = generated(capture, 1.5, -7, -4.25, -2.75f, 123, true);
    assert(result == 9.75);
}

int main(void) {
    HMODULE dll = LoadLibraryA(".\\target\\win64.dll");
    assert(dll);
    binary run = (binary)GetProcAddress(dll, "run_win64");
    generated = (mixed)GetProcAddress(dll, "call_mixed");
    assert(run && generated);
    for (uint64_t i = 0; i < 256; ++i) {
        uint64_t a = i * UINT64_C(0x9e3779b97f4a7c15);
        uint64_t b = ~i;
        assert(run(a, b) == 3 * (3 * a + (b ^ 13) + b) + (a ^ 13));
    }
    walk();
    FreeLibrary(dll);
    puts("Win64 native calls and RtlVirtualUnwind passed");
}
