// Confirm a real unwinder can cross both generated frames during a callback.
#include <stdint.h>
#include <unwind.h>
#include "platform_vectors.h"

static int seen;
static int planned;
static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *arg) {
    (void)arg;
    uintptr_t pc = _Unwind_GetRegionStart(ctx);
    if (!seen && planned == 2 && pc == (uintptr_t)typed_offsets) seen = 2;
    else if (!seen && planned == 1 && pc == (uintptr_t)typed_planned) seen = 2;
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

static singles4 inspect_stack(singles4 x, float a, float b, float c, float d, float e,
                              float f, float g, float h, float i, float j, singles4 y) {
    _Unwind_Backtrace(visit, 0);
    return summarise(x, a, b, c, d, e, f, g, h, i, j, y);
}

int main(void) {
    singles4 x = {1, 2, 3, 4};
    if (!check_vectors(13, 37)) return 1;
    if (typed_invoke(inspect, &x, &x) != &x || seen != 3) return 2;
    for (int i = 0; i < 4; ++i)
        if (x[i] != 2 * (i + 1)) return 3;
    // The two-vector signature fits the platform register convention.
    planned = 1;
    seen = 0;
    if (typed_planned(inspect, &x, &x) != &x || seen != 3) return 4;
    planned = 2;
    seen = 0;
    vector_cell cells[12], out;
    cells[0].v = cells[11].v = x;
    for (int i = 1; i < 11; ++i) cells[i].f = i;
    if (typed_offsets(inspect_stack, &out, cells) != &out || seen != 3) return 5;
    if (out.v[3] != 9) return 6;
    return 0;
}
