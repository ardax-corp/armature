// Freestanding C callers for typed multiway exits.
typedef unsigned long long Word;
typedef long long Signed;
#define I32_MAX 2147483647
#define I32_MIN (-I32_MAX - 1)
#define I64_MAX 9223372036854775807LL
#define I64_MIN (-I64_MAX - 1)

extern Word typed_switch_i32(int, Word, Word);
extern unsigned typed_switch_u32(unsigned);
extern Word typed_switch_twice(Signed, Word, Word, Word);
extern Signed typed_switch_checked(Signed, Signed);

int main(void) {
#ifdef TEST_TRAP
    // Overflow must trap before the wrapped result reaches I64_MIN.
    (void)typed_switch_checked(I64_MAX, 1);
    return 1;
#else
    Word a = 0x8123456789abcdefULL, b = 0xfedcba9876543210ULL;
    if (typed_switch_i32(I32_MIN, a, b) != a - b ||
        typed_switch_i32(I32_MAX, a, b) != b - a) return 1;
    if (typed_switch_i32(-1, a, b) != b || typed_switch_i32(0, a, b) != a ||
        typed_switch_i32(1, a, b) != a) return 2;
    if (typed_switch_i32(I32_MIN + 1, a, b) || typed_switch_i32(-2, a, b) ||
        typed_switch_i32(2, a, b) || typed_switch_i32(I32_MAX - 1, a, b)) return 3;
    if (typed_switch_u32(~0u) != 11 || typed_switch_u32(0) != 22 ||
        typed_switch_u32(0x80000000u) != 33) return 4;
    if (typed_switch_u32(1) != 1 || typed_switch_u32(0x7fffffffu) != 0x7fffffffu ||
        typed_switch_u32(0x80000001u) != 0x80000001u ||
        typed_switch_u32(~0u - 1) != ~0u - 1) return 5;

    static const Signed outer[] = {I64_MIN, I64_MIN + 1, -1, 0, I64_MAX - 1, I64_MAX};
    static const Word inner[] = {0, 1, I64_MAX, (Word)I64_MIN,
                                 (Word)I64_MIN + 1, ~0ULL - 1, ~0ULL};
    for (unsigned i = 0; i < sizeof(outer) / sizeof(*outer); ++i) {
        Signed x = outer[i];
        Word first = a, second = b;
        if (x == I64_MIN) { first = b; second = a; }
        if (x == I64_MAX) { first = I64_MAX; second = a; }
        if (x == -1) { first = b; second = ~0ULL; }
        for (unsigned j = 0; j < sizeof(inner) / sizeof(*inner); ++j) {
            Word y = inner[j], expected = y;
            if (y == ~0ULL || y == (Word)I64_MIN) expected = first;
            if (y == 0 || y == I64_MAX) expected = second;
            if (typed_switch_twice(x, y, a, b) != expected) return 6;
        }
    }

    if (typed_switch_checked(I64_MIN + 3, -3) != I64_MIN + 3 ||
        typed_switch_checked(I64_MAX - 5, 5) != 5 ||
        typed_switch_checked(-17, 17) != -17 ||
        typed_switch_checked(11, -32) != -21) return 7;
    return 0;
#endif
}
