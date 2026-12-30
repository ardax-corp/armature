// Freestanding Clang/MSVC ABI caller. This object has no CRT dependencies.
typedef unsigned long long word;
int _fltused;
struct pair { word key; double value; };
extern struct pair make_pair(word, double);
extern word combine(word, word);
extern word quotient(word, word, word, word);
extern word negative_to_word(double);
typedef double (*callback)(int, double, word, double, float, _Bool);
extern double call_mixed(callback, double, int, double, float, word, _Bool);

static double check(int a, double b, word c, double d, float e, _Bool f) {
    return a == -7 && b == -4.25 && c == 0xfedcba9876543210ULL &&
           d == 1.5 && e == -2.75f && f ? 8.25 : 0;
}

word run_win64(word a, word b) {
    if (call_mixed(check, 1.5, -7, -4.25, -2.75f, 0xfedcba9876543210ULL, 1) != 9.75)
        return 0;
    struct pair out = make_pair(b, -3.75);
    if (out.key != b || out.value != -3.75) return 1;
    if (negative_to_word(-0x1.8p63) != 0xc000000000000000ULL) return 2;
    if (quotient(a, b | 1, 17, 31) != ((a / (b | 1) + 17) ^ 31)) return 3;
    return combine(a, b);
}
