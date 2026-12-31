#include <stdint.h>
#include <unwind.h>

struct Trace {
    uintptr_t expected[3];
    unsigned frames;
    int64_t input;
};

static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *data) {
    struct Trace *trace = data;
    uintptr_t region = _Unwind_GetRegionStart(ctx);
    // Ignore the probe itself, then require three consecutive frames.
    if (!trace->frames && region != trace->expected[0]) return _URC_NO_REASON;
    if (region != trace->expected[trace->frames]) return _URC_END_OF_STACK;
    return ++trace->frames == 3 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

__attribute__((noinline)) static int64_t probe(struct Trace *trace, int64_t a, int64_t b, int64_t c, int64_t d,
                     int64_t e, int64_t f, int64_t g, int64_t h, int64_t i) {
    if (a == trace->input && a == b && b == c && c == d && d == e &&
        e == f && f == g && g == h && h == i) {
        _Unwind_Backtrace(visit, trace);
    }
    return a + 1;
}

int64_t probe_address(void) {
    return (int64_t)(intptr_t)probe;
}

__attribute__((noinline)) int64_t invoke_walk(int64_t entry, int64_t distance, int64_t x) {
    typedef int64_t (*Entry)(struct Trace *, int64_t);
    struct Trace trace = {{(uintptr_t)(entry + distance), (uintptr_t)entry, (uintptr_t)invoke_walk}, 0, x};
    int64_t result = ((Entry)(intptr_t)entry)(&trace, x);
    return trace.frames == 3 ? result : 0;
}
