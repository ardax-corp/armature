typedef long long Word;
extern Word guarded(Word, Word, Word (*)(Word, Word));

static Word verify(Word wrapped, Word x) {
    return wrapped == -9223372036854775807LL - 1 && x == 9223372036854775807LL;
}

int main(void) {
    return guarded(9223372036854775807LL, 1, verify) != 1;
}
