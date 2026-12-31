// Freestanding oracle for a sparse match, a longer if ladder and a join.
typedef long long Word;
extern Word typed_sparse(Word);
extern Word typed_if_chain(Word, Word, Word);
extern Word typed_join(Word, Word, Word);

static const Word keys[] = {
    11, -101, 704, 0, 4237, 7099, -4096, 55,
    33, 9223372036854775807LL, -77, 1024, -2, 99999, 79, -200,
};

static int lookup(Word key) {
    for (int i = 0; i < 16; ++i)
        if (key == keys[i]) return i;
    return 16;
}

static Word sparse(int index) {
    return index < 7 ? 101 + index : 999;
}

static int check(Word key, Word a, Word b) {
    int index = lookup(key);
    Word chain[] = {
        a, b, key, 20, a, b, key, 77, a, 108, 109, 112, 113, 114, 115, 116, b,
    };
    Word join[] = {a, b, a - b, 20, a + b, 19, 19, sparse(lookup(b)), b};
    if (typed_sparse(key) != sparse(index)) return 1;
    if (typed_if_chain(key, a, b) != chain[index]) return 2;
    if (typed_join(key, a, b) != (index < 9 ? join[index] : 19) + 1) return 3;
    return 0;
}

int main(void) {
    for (int i = 0; i < 16; ++i) {
        if (check(keys[i], 17, 11) || check(keys[i], -9, 42)) return 1;
        if (check(keys[i] - 1, 0, -101)) return 2;
        if (i != 9 && check(keys[i] + 1, 42, -8)) return 3;
    }
    if (check(-9223372036854775807LL - 1, 42, 0)) return 4;
    for (int i = -5000; i <= 8000; ++i)
        if (check(i, i + 1, i / 2)) return 5;
    return 0;
}
