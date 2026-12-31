// Trigger checked overflow in the lambda and walk from the reporter
// through the generated dispatcher to the original C caller.
#include <stdint.h>
#include <stdlib.h>
#include <unwind.h>

extern int64_t captured(int64_t, double, _Bool, int64_t);
extern int64_t apply_twice(const void *, int64_t);
extern int64_t invoke_capture(const void *, int64_t);
int main(void);

static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *state) {
    const uintptr_t chain[] = {
        (uintptr_t)invoke_capture, (uintptr_t)apply_twice, (uintptr_t)captured, (uintptr_t)main
    };
    unsigned *frame = state;
    uintptr_t pc = _Unwind_GetRegionStart(ctx);
    if (*frame == 0 && pc != chain[0]) return _URC_NO_REASON;
    if (pc != chain[*frame]) return _URC_END_OF_STACK;
    ++*frame;
    return *frame == 4 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

int64_t report(int64_t reason, int64_t site) {
    if (reason != 1 || site < 0) _Exit(2);
    unsigned frame = 0;
    _Unwind_Backtrace(visit, &frame);
    _Exit(frame == 4 ? 0 : 3);
}

int main(void) {
    (void)captured(INT64_MAX, 0.0, 1, 2);
    return 1;
}
