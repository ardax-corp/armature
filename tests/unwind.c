#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <unwind.h>

extern long call_if(int, long);
extern long forward_value(long);
extern long forward_stub(long);
extern long repeat_value(int, long, long, long);

#if defined(__x86_64__)
#define FIRST "rbx"
#define LAST "r13"
enum { first = 3, last = 13 };
#elif defined(__aarch64__)
#define FIRST "x19"
#define LAST "x21"
enum { first = 19, last = 21 };
#elif defined(__riscv)
#define FIRST "s1"
#define LAST "s3"
enum { first = 9, last = 19 };
#endif

static int walked, loops;
static int repeating;

static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    (void)data;
    uintptr_t start = _Unwind_GetRegionStart(context);
    if (walked == 0 && start == (uintptr_t)forward_value) {
        ++walked;
    } else if (walked == 1) {
        assert(start == (uintptr_t)forward_stub);
        ++walked;
    } else if (walked == 2) {
        assert(start == (repeating ? (uintptr_t)repeat_value : (uintptr_t)call_if));
        ++walked;
    } else if (walked == 3) {
        if (repeating) {
            assert(_Unwind_GetGR(context, first) == 0x12345678);
            assert(_Unwind_GetGR(context, last) == 0x23456789);
            ++loops;
        }
        ++walked;
        return _URC_END_OF_STACK;
    }
    return _URC_NO_REASON;
}

long inspect_stack(long a, long b, long c, long d, long e, long f, long g, long h, long *slot) {
    assert(a == b && b == c && c == d && d == e && e == f && f == g && g == h && h == *slot);
    assert(((uintptr_t)slot & 15) == 0);
    walked = 0;
    _Unwind_Backtrace(visit, NULL);
    assert(walked == 4);
    return *slot + 1;
}

int main(void) {
    assert(call_if(0, -7) == -7 && walked == 0);
    assert(call_if(1, 41) == 42 && walked == 4);
    repeating = 1;
    assert(repeat_value(0, 7, 11, -9) == -9 && loops == 0);
    // Keep distinct caller values live at the call instruction. The
    // stack walker must recover them through both generated frames and the stub.
    register long a0 __asm__(FIRST) = 0x12345678;
    register long a2 __asm__(LAST) = 0x23456789;
    __asm__ volatile("" : "+r"(a0), "+r"(a2));
    long value = repeat_value(5, 7, 11, 2);
    __asm__ volatile("" : "+r"(a0), "+r"(a2));
    assert(value == 97 && loops == 5);
    assert(a0 == 0x12345678 && a2 == 0x23456789);
    puts("ELF stack walk through relocated stub and callee-saved register recovery passed");
}
