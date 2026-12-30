#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <unwind.h>

extern long call_if(int, long);
extern long forward_value(long);

static int walked;

static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    (void)data;
    uintptr_t start = _Unwind_GetRegionStart(context);
    if (walked == 0 && start == (uintptr_t)forward_value) {
        ++walked;
    } else if (walked == 1) {
        assert(start == (uintptr_t)call_if);
        ++walked;
    } else if (walked == 2) {
        ++walked;
        return _URC_END_OF_STACK;
    }
    return _URC_NO_REASON;
}

long inspect_stack(long a, long b, long c, long d, long e, long f, long g, long h, long *slot) {
    assert(a == b && b == c && c == d && d == e && e == f && f == g && g == h && h == *slot);
    assert(((uintptr_t)slot & 15) == 0);
    _Unwind_Backtrace(visit, NULL);
    assert(walked == 3);
    return *slot + 1;
}

int main(void) {
    assert(call_if(0, -7) == -7 && walked == 0);
    assert(call_if(1, 41) == 42 && walked == 3);
    puts("ELF stack walk passed");
}
