// The host substitutes a checked enum tag for the first parameter.
// Private Bool results carry their value in bit zero.
typedef long long Word;
extern unsigned tag_0(Word), tag_1(Word), tag_2(Word), tag_3(Word);
extern Word tag_4(Word);
extern unsigned tag_5(Word, Word);
extern Word tag_6(Word);
extern unsigned tag_7(Word, Word, Word);

// Binary discriminants follow ir.coil. Use native unsigned comparisons as
// an independent oracle for simplify.coil's sign-based implementation.
static unsigned compare(Word op, Word x, Word y) {
    unsigned long long ux = x, uy = y;
    switch (op) {
        case 6: return x == y;
        case 7: return x < y;
        case 8: return ux < uy;
        case 9: return x != y;
        case 10: return x <= y;
        case 11: return ux <= uy;
        case 12: return x > y;
        case 13: return ux > uy;
        case 14: return x >= y;
        case 15: return ux >= uy;
        default: return 0;
    }
}

int main(void) {
    for (Word width = 0; width < 25; ++width) {
        if ((tag_0(width) & 1) != (width >= 13 && width <= 17)) return 1;
        if ((tag_1(width) & 1) != (width >= 4 && width <= 12)) return 2;
    }
    const Word values[] = {-2147483649LL, -2147483648LL, 0, 2147483647LL, 2147483648LL};
    for (Word op = 0; op < 27; ++op) {
        int shift = op >= 16 && op <= 20;
        if ((tag_2(op) & 1) != (unsigned)shift) return 3;
        if ((tag_3(op) & 1) != (op >= 6 && op <= 15)) return 4;
        for (int i = 0; i < 5; ++i) {
            int fits = shift || (op < 16 && i >= 1 && i <= 3);
            if ((tag_5(op, values[i]) & 1) != (unsigned)fits) return 5;
        }
    }
    const Word lanes[] = {16, 8, 4, 2, 4, 2};
    for (Word shape = 0; shape < 6; ++shape)
        if (tag_4(shape) != lanes[shape]) return 6;
    for (Word lane = 0; lane < 10; ++lane)
        if (tag_6(lane) != (lane < 4 ? lane + 9 : lane - 4)) return 7;
    static const Word limits[] = {-9223372036854775807LL - 1, -1, 0, 1, 9223372036854775807LL};
    for (Word op = 0; op < 27; ++op)
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                Word x = limits[i], y = limits[j];
                if ((tag_7(op, x, y) & 1) != compare(op, x, y)) return 8;
            }
    return 0;
}
