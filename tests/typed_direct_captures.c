// The generated dispatcher reads a fresh (I64, F64, Bool) snapshot for
// each invocation of captured. Both applications must see the same fields.
typedef long long Word;
extern Word captured(Word, double, _Bool, Word);

static int check(Word a, double b, _Bool add, Word x) {
    Word offset = add ? (Word)b : -(Word)b;
    Word first = a * x + offset;
    return captured(a, b, add, x) == a * first + offset;
}

int main(void) {
    for (Word n = -12; n <= 12; ++n) {
        double b = (double)n + 0.75;
        for (int add = 0; add <= 1; ++add) {
            if (!check(n, b, add, 0x12345678876543LL)) return 1;
            if (!check(-n, -b, add, -0x12345678876543LL)) return 2;
            if (!check(n, 0x1p44 + 0.5, add, n)) return 3;
        }
    }
    // A wide coefficient remains in range because the first input is zero.
    if (!check(-0x12345678876543LL, -7.75, 0, 0)) return 4;
    if (!check(0x12345678876543LL, 2.5, 1, 0)) return 5;
    return 0;
}
