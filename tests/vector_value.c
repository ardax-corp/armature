// Fixed-width GNU/Clang vector types, passed by value in the platform C ABI.
typedef unsigned char bytes __attribute__((vector_size(16)));
typedef unsigned short halves __attribute__((vector_size(16)));
typedef unsigned int words __attribute__((vector_size(16)));
typedef unsigned long long longs __attribute__((vector_size(16)));
typedef float singles __attribute__((vector_size(16)));
typedef double doubles __attribute__((vector_size(16)));

extern bytes value_bytes(bytes, bytes);
extern halves value_product(halves, halves);
extern words value_stack(words, words, words, words, words, words, words, words,
                         words, words, words, words, words, words, words, words, words);
extern longs value_last(longs, longs, longs, longs, longs, longs, longs, longs);
extern singles value_reverse(singles, singles);
extern doubles value_scale(doubles, doubles, doubles);

unsigned long long run_vector_value(void) {
    bytes b = value_bytes((bytes){1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},
                          (bytes){0});
    for (unsigned i = 0; i < 16; ++i)
        if (b[i] != 255 - i) return __LINE__;
    halves h = value_product((halves){1,2,3,4,5,6,7,8},
                             (halves){65535,65535,65535,65535,65535,65535,65535,65535});
    for (unsigned i = 0; i < 8; ++i)
        if (h[i] != 65535 - i) return __LINE__;
    words a = {1,2,3,4}, z = {0};
    words w = value_stack(a,a,a,a,a,a,a,a, (words){9,10,11,12},
                          z,z,z,z,z,z,z, (words){20,19,18,17});
    for (unsigned i = 0; i < 4; ++i)
        if (w[i] != 10 * i - 3) return __LINE__;
    longs zero = {0}, pattern = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
    longs last = value_last(zero,zero,zero,zero,zero,zero,zero,pattern);
    if (last[0] != pattern[0] || last[1] != pattern[1]) return __LINE__;
    singles f = value_reverse((singles){1,-2,3,-4}, (singles){2,3,4,5});
    if (f[0] != -9 || f[1] != -1 || f[2] != -5 || f[3] != -1) return __LINE__;
    doubles d = value_scale((doubles){99,101}, (doubles){3,-4}, (doubles){1.5,-2.5});
    if (d[0] != 6 || d[1] != 7.5) return __LINE__;
    return 0;
}

#ifdef NATIVE_TEST
int main(void) {
    return (int)run_vector_value();
}
#endif
