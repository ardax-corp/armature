// Feed the real operand queries inline and spilled format-35 enum payloads.
typedef unsigned long word;
typedef struct { long a, b; } Pair;
#if defined(__clang__)
#define IR(name) __asm__("armature::ir::" #name)
#else
#define IR(name) __asm__("\"armature::ir::" #name "\"")
#endif
extern Pair operands(word *, word *) IR(operands);
extern Pair vector_operands(word *, word *) IR(vector_operands);

static word context[1], failures;
word panic(word *ctx, word reason, word site) {
    // Short Permute payload, then a null Node (see --sites).
    if (ctx != context || reason || site != (failures ? 0UL : PERMUTE_SITE)) __builtin_trap();
    ++failures;
    return 0;
}

static int matches(Pair value, long a, long b) {
    return value.a == a && value.b == b;
}

int main(void) {
    // Slots in declaration order contain 11, 22, 33 and 44. A missing
    // operand is -1. Stores report the value before the address.
    static const struct { word count; long a, b; } expected[] = {
        {2,-1,-1}, {2,-1,-1}, {2,11,22}, {1,-1,-1}, {1,-1,-1},
        {2,-1,-1}, {3,22,33}, {3,22,33}, {3,22,33}, {2,11,22},
        {2,11,-1}, {2,22,-1}, {2,22,11}, {4,44,-1}, {3,33,22},
        {3,22,-1}, {3,33,11}, {5,44,-1}, {4,44,22}, {2,22,-1},
        {2,22,-1}, {3,-1,-1}, {3,-1,-1}, {3,-1,-1}, {2,-1,-1},
        {5,-1,-1}, // IndirectAt
        {2,-1,-1}, {2,22,-1}, // Map, Reinterpret
        {2,-1,-1}, {3,-1,-1}, // PackedCall, PackedDirect
        {5,-1,-1}, // Variadic
        {3,22,33}, // Select exposes both alternatives here, condition via fixed_inputs
        {6,-1,-1}, {4,-1,-1}, // VariadicAt, PackedCallAt
    };
    word fields[] = {11, 22, 33, 44, 55, 66};
    for (word i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        word n = expected[i].count;
        word node[] = {3, i, 1, (word)fields, n};
        if (!matches(operands(context, node), expected[i].a, expected[i].b)) return 1;
        if (n <= 4) {
            word local[] = {3, i, n << 8, 11, 22, 33, 44};
            if (!matches(operands(context, local), expected[i].a, expected[i].b)) return 2;
        }
    }
    word step[] = {3, 0, 3 << 8, 11, 22, 33};
    if (!matches(vector_operands(context, step), 22, 33)) return 3;
    step[1] = 1;
    if (!matches(vector_operands(context, step), 22, 33)) return 4;
    step[1] = 3; // CompareFloat
    if (!matches(vector_operands(context, step), 22, 33)) return 8;
    step[1] = 4; // Mask
    step[2] = 1 << 8;
    if (!matches(vector_operands(context, step), 11, -1)) return 9;
    step[1] = 2;
    step[2] = 2 << 8;
    if (!matches(vector_operands(context, step), 11, -1) || failures) return 5;
    step[2] = 1 << 8;
    if (!matches(vector_operands(context, step), 0, 0) || failures != 1) return 6;
    if (!matches(operands(context, 0), 0, 0) || failures != 2) return 7;
    return 0;
}
