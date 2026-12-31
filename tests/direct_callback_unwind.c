// Walk from the C dispatcher through the generated direct-call chain
// into the original C caller. Check both invocations of f in f(f(x)).
#include <stdint.h>
#include <unwind.h>

extern int64_t chain_word(int64_t, int64_t);
extern int64_t relay_word(int64_t, int64_t);
extern int64_t compose_word(int64_t, int64_t);
int main(void);

static unsigned calls, complete;

static _Unwind_Reason_Code visit(struct _Unwind_Context *ctx, void *state) {
    unsigned *frame = state;
    uintptr_t pc = _Unwind_GetRegionStart(ctx);
    const uintptr_t expected[] = {
        (uintptr_t)compose_word, (uintptr_t)relay_word,
        (uintptr_t)chain_word, (uintptr_t)main
    };
    if (!*frame && pc != expected[0]) return _URC_NO_REASON;
    if (pc != expected[*frame]) return _URC_END_OF_STACK;
    ++*frame;
    return *frame == 4 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

int64_t apply_word(int64_t token, int64_t x) {
    unsigned frame = 0;
    ++calls;
    _Unwind_Backtrace(visit, &frame);
    if (frame == 4) ++complete;
    return x + token;
}

// Other dispatchers referenced by the same object.
_Bool test_word(int64_t token, int64_t x) { return token == x; }
double apply_amount(int64_t token, double amount, int64_t n) {
    return token ? amount * n : amount;
}

int main(void) {
    if (chain_word(3, 10) != 28) return 1;
    return calls == 2 && complete == 2 ? 0 : 2;
}
