// Test-only mapping for one non-inlined expression in the toolkit's
// report table. A compiler driver would assign the native IDs directly.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern const uintptr_t coil_rt_report_texts[];
extern void coil_native_unwind(long, long, long);

static unsigned calls;

__attribute__((destructor)) static void verify_dispatch(void) {
    if (calls != 1) abort();
}

long report_panic(long context, long reason, long site) {
    if (!context || reason != 5 || site != 0) abort();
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
