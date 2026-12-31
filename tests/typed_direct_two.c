// The same dispatcher must load the integer environment for the first
// call and the double and boolean environment for the second.
typedef long long Word;
extern Word two(Word, double, _Bool);

static int check(Word n, double scale) {
    Word first = n + 3;
    Word factor = (Word)scale;
    return two(n, scale, 0) == first + 4 * factor &&
           two(n, scale, 1) == first + (4 + factor);
}

int main(void) {
    for (Word n = -16; n <= 16; ++n) {
        if (!check(n, (double)n + 0.5)) return 1;
        if (!check(0x12345678876543LL + n, -3.75)) return 2;
        if (!check(-0x12345678876543LL + n, 0x1p44 + (double)n + 0.75)) return 3;
    }
    return 0;
}
