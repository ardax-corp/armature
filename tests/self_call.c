// Exercise ir::call_result on scalar, vector and variadic calls and a miss.
// The tag numbers follow the declaration order in src/armature/ir.coil.
typedef unsigned long word;
#if defined(__clang__)
extern word *result(word *, word *) __asm__("armature::ir::call_result");
#else
extern word *result(word *, word *) __asm__("\"armature::ir::call_result\"");
#endif

static word ctx[1], width, other, frozen, packed, owners, reports, allocs, stop, last_site;

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    // Width::I64Pair is the physical result of PackedCall.
    if (context == ctx && !*ctx && kind == 2 && !data && !count && extra == 9) return &packed;
    // The fallback is Width::I64, a frozen unit variant.
    if (context != ctx || *ctx || kind != 2 || data || count || extra != 1) __builtin_trap();
    ++allocs;
    if (stop) *ctx = 2;
    return &frozen;
}

word coil_native_rc(word *context, word *value, word action) {
    if (context != ctx || *ctx || action || (value != &width && value != &other)) __builtin_trap();
    ++owners;
    return 0;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || reason || site >= CALL_SITE_COUNT) __builtin_trap();
    // Short and null prototypes fail at the same nested read. Short
    // payload and allocation failure each have a separate source site.
    if (reports && (site == last_site) != (reports == 1)) __builtin_trap();
    last_site = site;
    ++reports;
    return 0;
}

int main(void) {
    word node[] = {3, 21, 3 << 8, 0, 0, (word)&width};
    if (result(ctx, node) != &width || owners != 1) return 1;
    node[1] = 23;
    if (result(ctx, node) != &width || owners != 2) return 2;
    word proto[] = {2, 0, 2 << 8, 0, (word)&other};
    node[1] = 22;
    node[5] = (word)proto;
    if (result(ctx, node) != &other || owners != 3 || allocs || reports) return 3;
    proto[2] = 1 << 8;
    if (result(ctx, node) || reports != 1 || owners != 3) return 4;
    node[5] = 0;
    if (result(ctx, node) || reports != 2 || owners != 3) return 5;
    node[2] = 2 << 8;
    node[5] = 1;
    if (result(ctx, node) || reports != 3 || owners != 3) return 6;
    node[1] = 0;
    if (result(ctx, node) != &frozen || allocs != 1 || reports != 3 || owners != 3) return 7;
    stop = 1;
    if (result(ctx, node) || allocs != 2 || reports != 4 || owners != 3) return 8;
    // IndirectAt stores its five fields out of line. The last two
    // are source metadata and must not affect result selection.
    *ctx = 0;
    proto[2] = 2 << 8;
    word fields[] = {0, 0, (word)proto, 42, 0};
    word located[] = {3, 25, 1, (word)fields, 5};
    if (result(ctx, located) != &other || owners != 4 || reports != 4) return 9;
    word vector[] = {3, 28, 2 << 8, 0, 0};
    if (result(ctx, vector) != &packed || owners != 4 || reports != 4) return 10;
    word named[] = {3, 29, 3 << 8, 0, 0, 0};
    if (result(ctx, named) != &packed || owners != 4 || reports != 4) return 11;
    // Variadic stores its prototype after pointer, name and arguments.
    word var_fields[] = {0, 0, 0, (word)proto, 1};
    word variadic[] = {3, 30, 1, (word)var_fields, 5};
    if (result(ctx, variadic) != &other || owners != 5 || reports != 4) return 12;
    // Located variadic calls omit the name. The key and log follow the fixed count.
    word at_fields[] = {0, 0, (word)proto, 1, 42, 0};
    word at[] = {3, 32, 1, (word)at_fields, 6};
    if (result(ctx, at) != &other || owners != 6 || reports != 4) return 13;
    word packed_at[] = {3, 33, 4 << 8, 0, 0, 42, 0};
    if (result(ctx, packed_at) != &packed || owners != 6 || reports != 4) return 14;
    return 0;
}
