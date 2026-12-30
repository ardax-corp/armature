// Freestanding macOS caller and callee. No SDK or system libraries needed.
typedef unsigned long long word;
extern word combine(word, word);

word adjust(word a, word b) {
    return 3 * a + (b ^ 13);
}

word run_macho(word a, word b) {
    return combine(a, b) ^ (b + 1);
}
