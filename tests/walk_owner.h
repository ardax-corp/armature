// The fixture supplies generated_frame() for its emitted symbols.
// Require the unwinder to find the generated call and resume in main, or
// in the function named by WALK_CALLER.
#include <unwind.h>
#ifndef WALK_CALLER
#define WALK_CALLER main
int main(void);
#endif
static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    unsigned *depth = data;
    uintptr_t pc = _Unwind_GetRegionStart(context);
    if (*depth == 1) {
        if (pc != (uintptr_t)WALK_CALLER) __builtin_trap();
        *depth = 2;
        return _URC_END_OF_STACK;
    }
    if (generated_frame(pc)) *depth = 1;
    return _URC_NO_REASON;
}

static void check_stack(void) {
    unsigned depth = 0;
    _Unwind_Backtrace(visit, &depth);
    if (depth != 2) __builtin_trap();
}
