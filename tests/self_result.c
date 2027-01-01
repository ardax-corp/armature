// Exercise the real width predicates on enum handles with distinct identities.
typedef unsigned long word;
typedef struct { word kind, tag, fields; } Width;
enum { WIDTH_COUNT = 25 };
#if defined(__clang__)
extern Width *result(word *, Width *) __asm__("armature::ir::result_value");
#else
extern Width *result(word *, Width *) __asm__("\"armature::ir::result_value\"");
#endif
extern _Bool test_single_result(word *, Width *);
extern _Bool test_buffer_result(word *, Width *);
extern _Bool test_mixed64(word *, Width *);
extern _Bool test_two_fields(word *, Width *);
extern _Bool test_record_width(word *, Width *);
extern _Bool test_floating(word *, Width *);
extern _Bool test_signature_only(word *, Width *);
extern word test_width_bytes(word *, Width *);

static word ctx[1], calls, stop, reports, retained, last_site;
static Width input = {3, 0, 0}, variants[WIDTH_COUNT];

static void step(word *context) {
    if (context != ctx || *ctx) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

Width *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra >= WIDTH_COUNT) __builtin_trap();
    step(context);
    return &variants[extra];
}

word coil_native_eq(word *context, Width *a, Width *b) {
    if (a != &input || !b || b->tag >= WIDTH_COUNT || b != &variants[b->tag]) __builtin_trap();
    step(context);
    return a->tag == b->tag;
}

word coil_native_rc(word *context, Width *value, word action) {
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
    // The test table follows the declaration order of Width.
    const word bytes[] = {4, 8, 16, 1, 4, 8, 8, 8, 8, 16, 16, 16, 16, 8, 8, 8, 8, 8, 0,
                          16, 16, 16, 16, 16, 16};
    _Static_assert(sizeof(bytes) / sizeof(bytes[0]) == WIDTH_COUNT, "Width table");
    for (word i = 0; i < WIDTH_COUNT; ++i) variants[i] = (Width){3, i, 0};
    for (word i = 0; i < WIDTH_COUNT; ++i) {
        input.tag = i;
        calls = retained = 0;
        if (test_single_result(ctx, &input) != (i == 16 || i == 17)) return 5;
        if (test_buffer_result(ctx, &input) != (i >= 13 && i <= 17)) return 6;
        if (test_mixed64(ctx, &input) != (i == 11 || i == 12)) return 7;
        if (test_two_fields(ctx, &input) != (i >= 9 && i <= 12)) return 8;
        if (test_record_width(ctx, &input) != (i >= 6 && i <= 12)) return 9;
        if (test_floating(ctx, &input) != (i >= 4 && i <= 12)) return 10;
        if (test_signature_only(ctx, &input) != (i >= 13 && i <= 18)) return 11;
        if (calls || retained) return 12; // Tag matches need no runtime comparisons.
        if (test_width_bytes(ctx, &input) != bytes[i] || retained) return 13;
        calls = 0;
        Width *value = result(ctx, &input);
        if (i < 13 || i > 18) {
            if (value != &input || retained != 1 || calls) return 1;
        } else if (value != &variants[1] || retained || calls != 1) return 2;
    }
    // Normalizing a signature-only result still allocates Width::I64.
    input.tag = 15;
    stop = 1;
    calls = retained = 0;
    if (result(ctx, &input) || calls != stop || reports != 1 || retained) return 3;

    // I32 passes through all of test_width_bytes' remaining structural comparisons.
    input.tag = 0;
    *ctx = calls = stop = reports = 0;
    if (test_width_bytes(ctx, &input) != 4 || !calls) return 14;
    word total = calls;
    for (stop = 1; stop <= total; ++stop) {
        *ctx = calls = reports = 0;
        if (test_width_bytes(ctx, &input) || calls != stop || !reports || retained) return 4;
    }
    return 0;
}
