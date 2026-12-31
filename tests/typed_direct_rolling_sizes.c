typedef long long Word;
extern Word mixed(Word n);
extern Word delayed(Word n);

static Word expected(Word n, Word depth) {
    if (n <= 0) return 0;
    Word seeds = n < depth ? n : depth;
    Word rest = n - seeds;
    return seeds * 7 + rest * n + rest * (rest - 1) / 2;
}

int main(void) {
    for (Word n = -2; n <= 64; ++n) {
        if (mixed(n) != expected(n, 1)) return 1;
        if (delayed(n) != expected(n, 2)) return 2;
    }
    if (mixed(100003) != expected(100003, 1)) return 3;
    if (delayed(100003) != expected(100003, 2)) return 4;
    return 0;
}
