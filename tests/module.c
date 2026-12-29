// Freestanding so the same caller can be linked without a target sysroot.
typedef unsigned long long word;
extern word word_add(word, word);
extern word word_max(word, word);
extern word word_xor(word, word);

extern word walk(word, word, word);

word external_mix(word a, word b, word c, word d, word e, word f, word g, word h, word i, word j) {
    return a + c + e + g + i - b - d - f - h - j;
}

word run_module(word a, word b) {
    word depth = a & 3;
    word actual = walk(a, b, depth);
    word expected = 5 * (b - a) + a * depth;
    return (actual ^ expected) ^ word_xor(word_add(a, b), word_max(a, b));
}
