// Ordinary C signatures that mix vectors with scalars and records. Each
// generated function is called from C and calls C back twice.
#include <stdint.h>
#ifdef FREESTANDING
// scripts/check-macho.sh runs this file in an emulator without a C library.
#include <stddef.h>
#define exit(status) __builtin_trap()
#define fprintf(...) __builtin_trap()
#define printf(format, ...) (void)(int[]){__VA_ARGS__}
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#endif
#ifdef _WIN32
#include <windows.h>
#elif !defined PLAIN
#include <unwind.h>
#ifdef __APPLE__
#include <dlfcn.h>
#endif
#endif

typedef struct { float a, b; } singles;
typedef struct { int32_t a; float b; } int_single;
typedef struct { float a; int32_t b; } single_int;
typedef struct { int64_t a, b; } words;
typedef struct { double a, b; } doubles;
typedef struct { int64_t a; double b; } word_double;
typedef struct { double a; int64_t b; } double_word;
typedef struct { int64_t a, b, c; } triple;
typedef int8_t bytes16 __attribute__((vector_size(16)));
typedef int16_t halves8 __attribute__((vector_size(16)));
typedef int32_t ints4 __attribute__((vector_size(16)));
typedef int64_t words2 __attribute__((vector_size(16)));
typedef float singles4 __attribute__((vector_size(16)));
typedef double doubles2 __attribute__((vector_size(16)));

enum { RESULT = 100 };
static int finished, notes, results, walks, nested;

static void fill(int index, int slot, void *out, size_t size) {
    unsigned char *p = out;
    uint32_t state = (uint32_t)(index * 131 + slot + 1) * 2654435761u;
    for (size_t i = 0; i < size; ++i) {
        state = state * 1664525u + 1013904223u;
        p[i] = state >> 24;
    }
    if (size == 1) p[0] &= 1;
}

static void check(int index, int slot, const void *value, size_t size) {
    unsigned char expected[32];
    fill(index, slot, expected, size);
    if (memcmp(expected, value, size)) {
        fprintf(stderr, "case %d value %d differs\n", index, slot);
        exit(1);
    }
}

// A callee owns its parameters, also those it receives through a pointer.
static void overwrite(void *value, size_t size) {
    memset(value, 0xa5, size);
    __asm__ volatile("" ::: "memory");
}

// C can use every volatile register, including whole vectors on AArch64.
static void clobber(void) {
#if defined __x86_64__
    __asm__ volatile("pcmpeqd %%xmm0, %%xmm0\n pcmpeqd %%xmm1, %%xmm1\n pcmpeqd %%xmm2, %%xmm2\n"
                     "pcmpeqd %%xmm3, %%xmm3\n pcmpeqd %%xmm7, %%xmm7\n pcmpeqd %%xmm15, %%xmm15\n"
                     "mov $-1, %%rcx\n mov $-1, %%rdx\n mov $-1, %%rsi\n mov $-1, %%r10\n mov $-1, %%r11"
                     ::: "xmm0", "xmm1", "xmm2", "xmm3", "xmm7", "xmm15", "rcx", "rdx", "rsi", "r10", "r11");
#elif defined __aarch64__
    __asm__ volatile("movi v0.16b, #255\n movi v1.16b, #255\n movi v7.16b, #255\n movi v8.16b, #255\n"
                     "movi v15.16b, #255\n movi v16.16b, #255\n movi v31.16b, #255\n"
                     "mov x1, #-1\n mov x2, #-1\n mov x9, #-1\n mov x17, #-1"
                     ::: "v0", "v1", "v7", "v8", "v15", "v16", "v31", "x1", "x2", "x9", "x17");
#elif defined __riscv
    __asm__ volatile("li a1, -1\n li a2, -1\n li t0, -1\n li t6, -1\n"
                     "fmv.d.x fa0, a1\n fmv.d.x fa1, a1\n fmv.d.x ft0, a1\n fmv.d.x ft11, a1"
                     ::: "a1", "a2", "t0", "t6", "fa0", "fa1", "ft0", "ft11");
#endif
}

// The leading indirect result register is volatile, so C hides it itself.
#include "vector_signature.h"

static int depth;
static void nest(int index) {
    if (depth) return;
    depth = 1;
    invoke[index]();
    ++nested;
    depth = 0;
}

int again(void);
int again(void) {
    static int calls;
    clobber();
    return calls++ % 3 != 2;
}

#if !defined PLAIN && defined _WIN32
// The second function above this one: the generated one, then its caller.
static int unwinds(uintptr_t generated) {
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    for (int depth = 0; depth < 8 && ctx.Rip; ++depth) {
        DWORD64 base, establisher;
        void *data;
        PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
        if (!entry) return 0;
        int found = base + entry->BeginAddress == generated;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, entry, &ctx, &data, &establisher, NULL);
        if (!found) continue;
        // C called the generated function, so the next frame is invoke_N.
        entry = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
        return entry && base + entry->BeginAddress != generated;
    }
    return 0;
}
#elif !defined PLAIN
struct walk {
    uintptr_t generated;
    int stage;
};

static uintptr_t function_start(struct _Unwind_Context *ctx) {
#ifdef __APPLE__
    // The linker joins neighbors with equal compact unwind records, so the
    // region can start at an earlier function.
    Dl_info info;
    return dladdr((void *)(_Unwind_GetIP(ctx) - 1), &info) ? (uintptr_t)info.dli_saddr : 0;
#else
    return _Unwind_GetRegionStart(ctx);
#endif
}

static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *arg) {
    struct walk *walk = arg;
    uintptr_t start = function_start(ctx);
    if (walk->stage == 1) {
        // C called the generated function, so the next frame is invoke_N.
        walk->stage = start && start != walk->generated ? 2 : 3;
        return _URC_END_OF_STACK;
    }
    if (start == walk->generated) walk->stage = 1;
    return _URC_NO_REASON;
}

static int unwinds(uintptr_t generated) {
    struct walk walk = {generated, 0};
    _Unwind_Backtrace(visit, &walk);
    return walk.stage == 2;
}
#endif

void note(int index, const unsigned char *slots);
void note(int index, const unsigned char *slots) {
    for (int i = 0; i < 24; ++i)
        if (sizes[index][i]) check(index, i, slots + 16 * i, sizes[index][i]);
#ifndef PLAIN
    if (!unwinds((uintptr_t)entries[index])) {
        fprintf(stderr, "case %d could not be unwound\n", index);
        exit(1);
    }
    ++walks;
#endif
    ++notes;
    clobber();
}

void note_result(int index, const void *result);
void note_result(int index, const void *result) {
    check(index, RESULT, result, result_sizes[index]);
    ++results;
    clobber();
}

void (*target(int index))(void);
void (*target(int index))(void) {
    clobber();
    return targets[index];
}

#ifdef FREESTANDING
void *memset(void *out, int value, size_t size) {
    for (size_t i = 0; i < size; ++i) ((unsigned char *)out)[i] = (unsigned char)value;
    return out;
}

void *memcpy(void *out, const void *in, size_t size) {
    for (size_t i = 0; i < size; ++i) ((unsigned char *)out)[i] = ((const unsigned char *)in)[i];
    return out;
}

int memcmp(const void *a, const void *b, size_t size) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < size; ++i)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
#endif

int main(void) {
    for (int i = 0; i < CASES; ++i) {
        int before = finished;
        invoke[i]();
        // Both C callees call back into the generated function once.
        if (finished != before + 3) {
            fprintf(stderr, "case %d ran %d times\n", i, finished - before);
            return 1;
        }
    }
    printf("%d mixed vector signatures, %d callbacks, %d unwound frames\n", CASES, nested, walks);
    return nested == 2 * CASES && notes == 3 * CASES ? 0 : 1;
}
