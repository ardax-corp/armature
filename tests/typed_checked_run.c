typedef long long Word;
extern Word guarded(Word, Word, Word (*)(Word, Word));

extern Word twice_index(Word, Word);
extern double scaled_power(Word, Word, double);

static Word verify(Word wrapped, Word x) {
    return wrapped == -9223372036854775807LL - 1 && x == 9223372036854775807LL;
}

int main(void) {
    if (twice_index(7, 8) != 14 || twice_index(-2, -1) != -4) return 3;
    if (scaled_power(-3, 5, 0.25) != -242.75 || scaled_power(9, 0, 2.5) != 3.5) return 2;
    return guarded(9223372036854775807LL, 1, verify) != 1;
}
