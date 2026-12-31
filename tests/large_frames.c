// Walk C -> generated code -> C, and check the data on both sides of the call.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint64_t word;
typedef word (*callback)(word *, word *);
extern word large_frame(callback, word, word, word, word, word, word, word, word, word);
extern word spill_frame(word (*)(word *), word *);
static word clear_words(word *p) {
    for (int i = 0; i < 540; i++) p[i] = 0;
    return 17;
}
int main(void);

#if defined(_WIN32)
#include <windows.h>
static void step(CONTEXT *ctx, DWORD64 expected) {
    DWORD64 image, establisher;
    PVOID handler;
    PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ctx->Rip, &image, NULL);
    if (!entry || image + entry->BeginAddress != expected) abort();
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx->Rip, entry, ctx, &handler, &establisher, NULL);
}
#elif defined(__APPLE__)
#include <execinfo.h>
#else
static int generated_frame(uintptr_t pc) { return pc == (uintptr_t)large_frame; }
#include "walk_owner.h"
#endif

__attribute__((noinline)) static word inspect(word *buf, word *extra) {
    if ((uintptr_t)extra & 15 || (uintptr_t)extra - (uintptr_t)buf < 65536 ||
        buf[0] != 1 || buf[8191] != 9 || *extra != 8) abort();
#if defined(_WIN32)
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    step(&ctx, (DWORD64)inspect);
    step(&ctx, (DWORD64)large_frame);
    DWORD64 image;
    PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
    if (!entry || image + entry->BeginAddress != (DWORD64)main) abort();
#elif defined(__APPLE__)
    void *stack[4];
    if (backtrace(stack, 4) < 3 || (uintptr_t)stack[1] - (uintptr_t)large_frame >= 2048 ||
        (uintptr_t)stack[2] - (uintptr_t)main >= 2048) abort();
#else
    check_stack();
#endif
    buf[8191] = 34;
    return *extra;
}

#if defined(__linux__)
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
static unsigned char alt[65536];
static uintptr_t guard, page;
static void fault(int sig, siginfo_t *info, void *ctx) {
    (void)ctx;
    _exit(sig == SIGSEGV && (uintptr_t)info->si_addr - guard < page ? 0 : 2);
}

// Make the full range resident before protecting a page in its middle.
// Neither the explicit stores nor the callback require that middle page.
__attribute__((noinline)) static void prepare(void) {
    volatile unsigned char space[81920];
    for (size_t i = 0; i < sizeof space; i += 4096) space[i] = 0;
}
static word missed(word *buf, word *extra) {
    (void)buf;
    (void)extra;
    _exit(3);
}
static int test_guard(void) {
    page = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (!page || page > 16384) return 1;
    pid_t pid = fork();
    if (pid < 0) return 1;
    if (!pid) {
        stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt};
        struct sigaction sa = {.sa_flags = SA_SIGINFO | SA_ONSTACK, .sa_sigaction = fault};
        sigemptyset(&sa.sa_mask);
        if (sigaltstack(&ss, NULL) || sigaction(SIGSEGV, &sa, NULL)) _exit(4);
        prepare();
        guard = ((uintptr_t)&ss & -page) - 32768;
        if (mprotect((void *)guard, page, PROT_NONE)) _exit(5);
        large_frame(missed, 1, 2, 3, 4, 5, 6, 7, 8, 9);
        _exit(6);
    }
    int status;
    return waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status);
}
#endif

int main(void) {
    word values[540];
    for (int i = 0; i < 540; i++) values[i] = i + 1;
    if (spill_frame(clear_words, values) != 17 + 540 * 541 / 2 || values[539]) return 3;
    if (large_frame(inspect, 1, 2, 3, 4, 5, 6, 7, 8, 9) != 42) return 1;
#if defined(__linux__)
    if (test_guard()) return 2;
#endif
    return 0;
}
