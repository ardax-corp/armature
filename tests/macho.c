// Freestanding macOS caller and callee. No SDK or system libraries needed.
typedef unsigned long long word;
extern word combine(word, word);

word adjust(word a, word b) {
    return 3 * a + (b ^ 13);
}

word run_macho(word a, word b) {
#ifdef __arm64__
    extern _Bool check_darwin(word, word);
    if (!check_darwin(a, b)) return 0;
#endif
    return combine(a, b) ^ (b + 1);
}
