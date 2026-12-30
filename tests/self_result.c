// Exercise armature::ir::result_value on every Width variant. Use
// distinct handles for the same tag so pointer equality cannot pass.
typedef unsigned long word;
#if defined(__clang__)
extern word *result(word *, word *) __asm__("armature::ir::result_value");
#else
extern word *result(word *, word *) __asm__("\"armature::ir::result_value\"");
#endif

static word ctx[1], input, variants[19], calls, stop, reports, retained, last_site;

static void step(word *context) {
    if (context != ctx || *ctx) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra >= 19) __builtin_trap();
    step(context);
    return &variants[extra];
}

word coil_native_eq(word *context, word *a, word *b) {
    if (a != &input || !b || *b >= 19 || b != &variants[*b]) __builtin_trap();
    step(context);
    return *a == *b;
}

word coil_native_rc(word *context, word *value, word action) {
    if (context != ctx || *ctx || action || value != &input) __builtin_trap();
    ++retained;
    return 0;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || !*ctx || reason || (reports && last_site == site)) __builtin_trap();
    last_site = site;
    ++reports;
    return 0;
}

int main(void) {
    for (word i = 0; i < 19; ++i) variants[i] = i;
    for (input = 0; input < 19; ++input) {
        calls = retained = 0;
        word *value = result(ctx, &input);
        if (input < 13) {
            if (value != &input || retained != 1 || calls != 12) return 1;
        } else {
            if (value != &variants[1] || retained || calls > 13) return 2;
            if (input == 18 && calls != 3) return 3; // Void short circuits.
        }
    }
    // F64QuadResult is the last comparison, then Width::I64 is fetched.
    input = 15;
    for (stop = 1; stop <= 13; ++stop) {
        *ctx = calls = retained = 0;
        if (result(ctx, &input) || calls != stop || reports != stop || retained) return 4;
    }
    return 0;
}
