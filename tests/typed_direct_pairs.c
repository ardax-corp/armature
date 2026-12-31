// The high result is defined after the first select and must survive the second.
typedef long long integer;
typedef unsigned long long bits;
typedef struct { integer low; double high; } pair;
extern pair typed_pair_select(integer, double, _Bool, integer, integer);

int main(void) {
    const integer word = -0x123456789abcdefLL;
    const integer x = 0x100000000000003LL, y = -17;
    const bits samples[] = {
        0x8000000000000000ULL, 0x7ff8000000000037ULL, 1, 0xc018000000000000ULL
    };
    for (int i = 0; i < 4; ++i) {
        union { bits u; double d; } value = {samples[i]}, back;
        for (int choose = 0; choose < 2; ++choose) {
            pair result = typed_pair_select(word, value.d, choose, x, y);
            if (result.low != ((choose ? word : x) ^ (choose ? x : y))) return 1;
            back.d = result.high;
            if (back.u != value.u) return 2;
        }
    }
    return 0;
}
