// Values that generated code keeps in preserved registers across a call, and
// the registers of its caller.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t word;
typedef word (*callback)(word, word *);
typedef word *(*hold)(callback, int64_t, word *, double *);
#define SHAPES(X) X(0, 1) X(3, 0) X(0, 5) X(2, 9) X(3, 10) X(4, 3)
#define DECLARE(w, d) extern word *hold_##w##_##d(callback, int64_t, word *, double *);
SHAPES(DECLARE)

static hold current;
static word calls;

#if defined(_WIN32)
#include <windows.h>
// Everything that the Windows x64 ABI preserves, except RBP and RSP.
typedef struct {
    word integers[7];
    word pad;
    word floats[20];
} registers;
static registers pattern __attribute__((aligned(16)));

// Load the pattern, call the function and store the registers it returns with.
extern word *with_pattern(callback, int64_t, word *, double *, hold, const registers *, registers *);
__asm__(".text\n"
        ".globl with_pattern\n"
        ".def with_pattern; .scl 2; .type 32; .endef\n"
        ".seh_proc with_pattern\n"
        "with_pattern:\n"
        "push %rbp\n.seh_pushreg %rbp\n"
        "push %rbx\n.seh_pushreg %rbx\n"
        "push %rsi\n.seh_pushreg %rsi\n"
        "push %rdi\n.seh_pushreg %rdi\n"
        "push %r12\n.seh_pushreg %r12\n"
        "push %r13\n.seh_pushreg %r13\n"
        "push %r14\n.seh_pushreg %r14\n"
        "push %r15\n.seh_pushreg %r15\n"
        "sub $200, %rsp\n.seh_stackalloc 200\n"
        "movaps %xmm6, 32(%rsp)\n.seh_savexmm %xmm6, 32\n"
        "movaps %xmm7, 48(%rsp)\n.seh_savexmm %xmm7, 48\n"
        "movaps %xmm8, 64(%rsp)\n.seh_savexmm %xmm8, 64\n"
        "movaps %xmm9, 80(%rsp)\n.seh_savexmm %xmm9, 80\n"
        "movaps %xmm10, 96(%rsp)\n.seh_savexmm %xmm10, 96\n"
        "movaps %xmm11, 112(%rsp)\n.seh_savexmm %xmm11, 112\n"
        "movaps %xmm12, 128(%rsp)\n.seh_savexmm %xmm12, 128\n"
        "movaps %xmm13, 144(%rsp)\n.seh_savexmm %xmm13, 144\n"
        "movaps %xmm14, 160(%rsp)\n.seh_savexmm %xmm14, 160\n"
        "movaps %xmm15, 176(%rsp)\n.seh_savexmm %xmm15, 176\n"
        ".seh_endprologue\n"
        // Fifth to seventh argument, above 264 pushed bytes and the home area.
        "mov 312(%rsp), %rax\n"
        "mov (%rax), %rbx\n"
        "mov 8(%rax), %rsi\n"
        "mov 16(%rax), %rdi\n"
        "mov 24(%rax), %r12\n"
        "mov 32(%rax), %r13\n"
        "mov 40(%rax), %r14\n"
        "mov 48(%rax), %r15\n"
        "movaps 64(%rax), %xmm6\n"
        "movaps 80(%rax), %xmm7\n"
        "movaps 96(%rax), %xmm8\n"
        "movaps 112(%rax), %xmm9\n"
        "movaps 128(%rax), %xmm10\n"
        "movaps 144(%rax), %xmm11\n"
        "movaps 160(%rax), %xmm12\n"
        "movaps 176(%rax), %xmm13\n"
        "movaps 192(%rax), %xmm14\n"
        "movaps 208(%rax), %xmm15\n"
        "call *304(%rsp)\n"
        "mov 320(%rsp), %rcx\n"
        "mov %rbx, (%rcx)\n"
        "mov %rsi, 8(%rcx)\n"
        "mov %rdi, 16(%rcx)\n"
        "mov %r12, 24(%rcx)\n"
        "mov %r13, 32(%rcx)\n"
        "mov %r14, 40(%rcx)\n"
        "mov %r15, 48(%rcx)\n"
        "movaps %xmm6, 64(%rcx)\n"
        "movaps %xmm7, 80(%rcx)\n"
        "movaps %xmm8, 96(%rcx)\n"
        "movaps %xmm9, 112(%rcx)\n"
        "movaps %xmm10, 128(%rcx)\n"
        "movaps %xmm11, 144(%rcx)\n"
        "movaps %xmm12, 160(%rcx)\n"
        "movaps %xmm13, 176(%rcx)\n"
        "movaps %xmm14, 192(%rcx)\n"
        "movaps %xmm15, 208(%rcx)\n"
        "movaps 32(%rsp), %xmm6\n"
        "movaps 48(%rsp), %xmm7\n"
        "movaps 64(%rsp), %xmm8\n"
        "movaps 80(%rsp), %xmm9\n"
        "movaps 96(%rsp), %xmm10\n"
        "movaps 112(%rsp), %xmm11\n"
        "movaps 128(%rsp), %xmm12\n"
        "movaps 144(%rsp), %xmm13\n"
        "movaps 160(%rsp), %xmm14\n"
        "movaps 176(%rsp), %xmm15\n"
        "add $200, %rsp\n"
        "pop %r15\n"
        "pop %r14\n"
        "pop %r13\n"
        "pop %r12\n"
        "pop %rdi\n"
        "pop %rsi\n"
        "pop %rbx\n"
        "pop %rbp\n"
        "ret\n"
        ".seh_endproc\n");

static void step(CONTEXT *ctx, DWORD64 expected) {
    DWORD64 image, establisher;
    PVOID handler;
    PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ctx->Rip, &image, NULL);
    if (!entry || image + entry->BeginAddress != expected) abort();
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx->Rip, entry, ctx, &handler, &establisher, NULL);
}

static word *run(hold f, callback g, int64_t n, word *words, double *doubles) {
    registers after __attribute__((aligned(16)));
    for (unsigned i = 0; i < sizeof pattern / 8; i++)
        ((word *)&pattern)[i] = UINT64_C(0x9e3779b97f4a7c15) * (i + 1);
    word *result = with_pattern(g, n, words, doubles, f, &pattern, &after);
    after.pad = pattern.pad;
    if (memcmp(&after, &pattern, sizeof after)) abort();
    return result;
}
#else
static word *run(hold f, callback g, int64_t n, word *words, double *doubles) {
    return f(g, n, words, doubles);
}
#endif

__attribute__((noinline)) static word reply(word n, word *words) {
    (void)words;
    calls++;
#if defined(_WIN32)
    // The system's unwinder recovers every register of the caller.
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    step(&ctx, (DWORD64)reply);
    step(&ctx, (DWORD64)current);
    word integers[] = {ctx.Rbx, ctx.Rsi, ctx.Rdi, ctx.R12, ctx.R13, ctx.R14, ctx.R15};
    if (memcmp(integers, pattern.integers, sizeof integers)) abort();
    if (memcmp(&ctx.Xmm6, pattern.floats, sizeof pattern.floats)) abort();
    DWORD64 image;
    PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
    if (!entry || image + entry->BeginAddress != (DWORD64)with_pattern) abort();
#endif
    return n * 3 + 1;
}

static int check(hold f, unsigned words, unsigned doubles) {
    for (int64_t n = 1; n < 20; n += 3) {
        word actual[5], expected[5];
        double x[11], y[11];
        for (unsigned i = 0; i < 5; i++) actual[i] = expected[i] = 1000 * i + 17;
        for (unsigned i = 0; i < 11; i++) x[i] = y[i] = i + 1;
        for (int64_t k = n; k > 0; k--) {
            word before = (word)k * 3 + 1;
            double first = y[0];
            for (unsigned i = 0; i < words; i++) {
                word old = expected[i];
                expected[i] += before;
                before = old;
            }
            for (unsigned i = 0; i < doubles; i++) y[i] += i + 1 < doubles ? y[i + 1] : first;
        }
        current = f;
        calls = 0;
        if (run(f, reply, n, actual, x) != actual || calls != (word)n) return 1;
        if (memcmp(actual, expected, sizeof actual) || memcmp(x, y, sizeof x)) return 1;
    }
    return 0;
}

int main(void) {
#define CHECK(w, d) if (check(hold_##w##_##d, w, d)) { puts(#w " words, " #d " doubles"); return 1; }
    SHAPES(CHECK)
    return 0;
}
