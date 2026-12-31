// An explicit failure return must leave conditional inputs live while
// releasing ordinary owners exactly once in the producer's chosen order.
typedef unsigned long long Handle;
extern Handle typed_rotate(Handle, Handle, unsigned, _Bool);
extern Handle typed_outer(Handle, Handle, Handle, unsigned);
extern Handle typed_stage(Handle, Handle, Handle, unsigned);

static const Handle input = 0x123400000001ULL, replacement = 0x897600000000ULL;
static unsigned step, errors, consumed;

#ifdef WALK_CLEANUP
#include <stdint.h>
#include <unwind.h>
int main(void);
static unsigned depth, nested_call;

static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    (void)data;
    uintptr_t start = _Unwind_GetRegionStart(context);
    if (!depth) {
        if (start == (uintptr_t)typed_stage) ++depth;
    } else if (depth == 1 && nested_call) {
        if (start != (uintptr_t)typed_outer) ++errors;
        ++depth;
    } else {
        if (start != (uintptr_t)main) ++errors;
        ++depth;
        return _URC_END_OF_STACK;
    }
    return _URC_NO_REASON;
}
#endif

void host_observe(Handle first, Handle second) {
    if (step++ != 0 || first != input || second != input) ++errors;
}

Handle host_replace(Handle original, unsigned mode) {
    if (step++ != 1 || original != input) ++errors;
    if (!mode) return 0;
    ++consumed;
    return mode == 1 ? replacement : original;
}

void host_dispose(Handle temporary) {
#ifdef WALK_CLEANUP
    depth = 0;
    _Unwind_Backtrace(visit, 0);
    if (depth != 2 + nested_call) ++errors;
#endif
    if ((step != 2 && step != 3) || temporary != 5 - step) ++errors;
    ++step;
}

static Handle committed;
void host_commit(Handle h) {
    if (committed) ++errors;
    committed = h;
}

int main(void) {
    for (unsigned n = 0; n < 64; ++n) {
        committed = 0;
        if (typed_rotate(input, replacement, n, 0) || committed) return 2;
        Handle out = typed_rotate(input, replacement, n, 1);
        if (out != (n & 1 ? replacement : input)) return 3;
        if (committed != (n & 1 ? input : replacement) || errors) return 4;
    }
    for (unsigned nested = 0; nested < 2; ++nested) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            step = consumed = 0;
#ifdef WALK_CLEANUP
            nested_call = nested;
#endif
            Handle out = nested ? typed_outer(input, 2, 3, mode) : typed_stage(input, 2, 3, mode);
            Handle expected = mode == 1 ? replacement : mode || nested ? input : 0;
            if (out != expected || step != 4 || errors || consumed != !!mode) return 1;
        }
    }
    return 0;
}
