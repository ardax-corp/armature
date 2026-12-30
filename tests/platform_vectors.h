// Fixed-width default C vector ABI, including unused argument positions.
typedef unsigned int words4 __attribute__((vector_size(16)));
typedef float singles4 __attribute__((vector_size(16)));
extern singles4 value_reverse(singles4, singles4);
extern words4 value_words(words4, words4, words4, words4, words4, words4,
                          words4, words4, words4, words4, words4, words4,
                          words4, words4, words4, words4, words4);

static int check_vectors(unsigned int a, unsigned int b) {
    singles4 got = value_reverse((singles4){1,-2,3,-4}, (singles4){2,3,4,5});
    if (got[0] != -9 || got[1] != -1 || got[2] != -5 || got[3] != -1) return 0;
    words4 x = {a, b, ~a, ~b};
    words4 y = {b, a, 17, 0x80000000u};
    words4 z = {1, 2, 3, 4};
    words4 w = {9, 8, 7, 6};
    words4 zero = {0};
    words4 result = value_words(x, zero, z, y, w, zero, zero, zero,
                                x, zero, zero, zero, zero, zero, zero, zero, y);
    for (int i = 0; i < 4; ++i) {
        unsigned int expected = ((y[i] - x[i]) + (y[i] + w[i])) ^ (z[i] ^ x[i]);
        if (result[i] != expected) return 0;
    }
    return 1;
}

#ifdef VECTOR_MAIN
int main(void) {
    return !(check_vectors(0, ~0u) && check_vectors(13, 37));
}
#endif
