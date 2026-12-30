// Test-only mapping for one non-inlined expression in the toolkit's
// report table. A compiler driver would assign the native IDs directly.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern const uintptr_t coil_rt_report_texts[];
extern void coil_native_unwind(long, long, long);

static unsigned calls;
#ifdef OWNED
#ifdef SPILL_SHARE
#define FIRST_LIVE 0
#else
#define FIRST_LIVE 1
#endif
static unsigned queued, completed;
extern void coil_native_defer(long, long (*)(long, long *), const long *, long);
extern long coil_native_rc(long, long, long);

static long release_words(long context, long *words) {
    if (queued != 1 || completed || (FIRST_LIVE && words[0])) abort();
    for (int i = FIRST_LIVE; i < OWNED; ++i) {
        if (!words[i]) abort();
        coil_native_rc(context, words[i], 1);
    }
    ++completed;
    return 0;
}

long queue_cleanup(long context, const long *words, long n) {
    if (calls != 1 || queued || n != OWNED || (FIRST_LIVE && words[0])) abort();
    ++queued;
    coil_native_defer(context, release_words, words, n);
    return 0;
}
#endif

__attribute__((destructor)) static void verify_dispatch(void) {
    if (calls != 1) abort();
#ifdef OWNED
    if (completed != 1) abort();
#endif
}

long report_panic(long context, long reason, long site) {
    if (!context || reason != EXPECTED_REASON || site != EXPECTED_SITE) abort();
    const uintptr_t *table = coil_rt_report_texts;
    // Nine header words followed by one message pointer per trap code.
    const uintptr_t *sites = table + 9 + table[8];
    const uintptr_t *frames = sites + 1 + sites[0];
    for (uintptr_t i = 0; i < sites[0]; ++i) {
        if (frames[i] && !strcmp((const char *)frames[i], EXPECTED_FRAME "\n")) {
            ++calls;
            coil_native_unwind(context, reason, i);
            return 0;
        }
    }
    abort();
}
