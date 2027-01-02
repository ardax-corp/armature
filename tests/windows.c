// Native Windows integration for the cross-compiled AMD64 COFF fixtures.
#include <windows.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

typedef uint64_t (*binary)(uint64_t, uint64_t);

typedef double (*callback)(int, double, uint64_t, double, float, bool);
typedef double (*mixed)(callback, double, int, double, float, uint64_t, bool);
typedef float singles4 __attribute__((vector_size(16)));
typedef singles4 (*vector_callback)(singles4, double, float, singles4, singles4,
                                    singles4, singles4, singles4);
typedef double (*vector_caller)(vector_callback, singles4 *, float, double);
static vector_caller generated_vectors;
static mixed generated;
static DWORD64 parent;

// The size of the register saves between RBP and the saved RBP.
static DWORD64 saved_bytes(DWORD64 function) {
    DWORD64 image;
    PRUNTIME_FUNCTION record = RtlLookupFunctionEntry(function, &image, NULL);
    assert(record);
    const uint8_t *info = (const uint8_t *)(image + record->UnwindData);
    DWORD64 bytes = 0;
    // Two bytes for each code, in reverse. The last one pushes RBP.
    for (int i = 0; i < info[2] - 1; ++i) {
        uint8_t code = info[5 + 2 * i];
        switch (code & 15) {
        case 0: bytes += 8; break;                     // PUSH_NONVOL
        case 2: bytes += 8 * (code >> 4) + 8; break;   // ALLOC_SMALL
        case 3: break;                                 // SET_FPREG
        case 8: ++i; break;                            // SAVE_XMM128 and its offset
        default: assert(!"unexpected unwind code");
        }
    }
    return bytes;
}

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
    assert(ctx.Rsp == frame + saved_bytes((DWORD64)generated) + 16);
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

// The callback runs with both private copies and stack pointers live.
__declspec(noinline) static singles4 capture_vectors(singles4 a, double x, float y,
        singles4 b, singles4 c, singles4 d, singles4 e, singles4 f) {
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    step(&ctx, (DWORD64)&capture_vectors);
    DWORD64 frame = ctx.Rbp;
    // Four home slots, four stack pointers, six 16-byte copies.
    assert(frame >= ctx.Rsp + 160);
    step(&ctx, (DWORD64)generated_vectors);
    assert(ctx.Rsp == frame + saved_bytes((DWORD64)generated_vectors) + 16);
    DWORD64 image = 0;
    PRUNTIME_FUNCTION record = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
    assert(record && image + record->BeginAddress == parent);
    assert(x == 3.5 && y == 2);
    return a + b + c + d + e + f;
}

__declspec(noinline) static void walk_vectors(void) {
    parent = (DWORD64)&walk_vectors;
    singles4 inputs[6];
    for (int i = 0; i < 6; ++i) inputs[i] = (singles4){i + 1, 2, 3, 4};
    double result = generated_vectors(capture_vectors, inputs, 2, 3.5);
    assert(result == 7 && inputs[0][0] == 21 && inputs[0][3] == 24);
}

int main(void) {
    HMODULE dll = LoadLibraryA(".\\target\\win64.dll");
    assert(dll);
    binary run = (binary)GetProcAddress(dll, "run_win64");
    generated = (mixed)GetProcAddress(dll, "call_mixed");
    generated_vectors = (vector_caller)GetProcAddress(dll, "typed_many");
    assert(run && generated && generated_vectors);
    for (uint64_t i = 0; i < 256; ++i) {
        uint64_t a = i * UINT64_C(0x9e3779b97f4a7c15);
        uint64_t b = ~i;
        assert(run(a, b) == 3 * (3 * a + (b ^ 13) + b) + (a ^ 13));
    }
    walk();
    walk_vectors();
    FreeLibrary(dll);
    puts("Win64 native calls and RtlVirtualUnwind passed");
}
