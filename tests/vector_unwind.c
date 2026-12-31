// Confirm a real unwinder can cross both generated frames during a callback.
#include <stdint.h>
#include <unwind.h>
#include "platform_vectors.h"

static int seen;
static int planned;
static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *arg) {
    (void)arg;
    uintptr_t pc = _Unwind_GetRegionStart(ctx);
    if (!seen && planned && pc == (uintptr_t)typed_planned) seen = 2;
    else if (!seen && !planned && pc == (uintptr_t)invoke_vec) seen = 1;
    else if (seen == 1) {
        if (pc != (uintptr_t)typed_invoke) return _URC_END_OF_STACK;
        seen = 2;
    } else if (seen == 2) {
        seen = 3;
        return _URC_END_OF_STACK;
    }
    return _URC_NO_REASON;
}

static singles4 inspect(singles4 x, singles4 y) {
    _Unwind_Backtrace(visit, 0);
    return x + y;
}

int main(void) {
    singles4 x = {1, 2, 3, 4};
    if (!check_vectors(13, 37)) return 1;
    if (typed_invoke(inspect, &x, &x) != &x || seen != 3) return 2;
    for (int i = 0; i < 4; ++i)
        if (x[i] != 2 * (i + 1)) return 3;
#ifdef __riscv
    // LP64D should unwind directly from inspect through the typed caller.
    planned = 1;
    seen = 0;
    if (typed_planned(inspect, &x, &x) != &x || seen != 3) return 4;
#endif
    return 0;
}
