// Exercise armature::ir::result_value on every Width variant. Use
// distinct handles for the same tag so pointer equality cannot pass.
typedef unsigned long word;
enum { WIDTH_COUNT = 25 };
#if defined(__clang__)
#define IR(name) __asm__("armature::ir::" #name)
#else
#define IR(name) __asm__("\"armature::ir::" #name "\"")
#endif
extern word *result(word *, word *) IR(result_value);
extern _Bool single_result(word *, word *) IR(single_result);
extern _Bool buffer_result(word *, word *) IR(buffer_result);
extern _Bool mixed64(word *, word *) IR(mixed64);
extern _Bool two_fields(word *, word *) IR(two_fields);
extern _Bool record_width(word *, word *) IR(record_width);
extern _Bool floating(word *, word *) IR(floating);
extern _Bool signature_only(word *, word *) IR(signature_only);
extern word width_bytes(word *, word *) IR(width_bytes);

static word ctx[1], input, variants[WIDTH_COUNT], calls, stop, reports, retained, last_site;

static void step(word *context) {
    if (context != ctx || *ctx) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra >= WIDTH_COUNT) __builtin_trap();
    step(context);
    return &variants[extra];
}

word coil_native_eq(word *context, word *a, word *b) {
    if (a != &input || !b || *b >= WIDTH_COUNT || b != &variants[*b]) __builtin_trap();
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
    for (word i = 0; i < WIDTH_COUNT; ++i) variants[i] = i;
    // The test table follows the declaration order of Width.
    const word bytes[] = {4, 8, 16, 1, 4, 8, 8, 8, 8, 16, 16, 16, 16, 8, 8, 8, 8, 8, 0,
                          16, 16, 16, 16, 16, 16};
    _Static_assert(sizeof(bytes) / sizeof(bytes[0]) == WIDTH_COUNT, "Width table");
    for (input = 0; input < WIDTH_COUNT; ++input) {
        retained = 0;
        if (single_result(ctx, &input) != (input == 16 || input == 17)) return 5;
        if (buffer_result(ctx, &input) != (input >= 13 && input <= 17)) return 6;
        if (mixed64(ctx, &input) != (input == 11 || input == 12)) return 7;
        if (two_fields(ctx, &input) != (input >= 9 && input <= 12)) return 8;
        if (record_width(ctx, &input) != (input >= 6 && input <= 12)) return 9;
        if (floating(ctx, &input) != (input >= 4 && input <= 12)) return 10;
        if (signature_only(ctx, &input) != (input >= 13 && input <= 18)) return 11;
        if (width_bytes(ctx, &input) != bytes[input] || retained) return 12;
        calls = 0;
        word *value = result(ctx, &input);
        if (input < 13 || input > 18) {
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
