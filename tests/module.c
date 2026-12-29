// Freestanding so the same caller can be linked without a target sysroot.
typedef unsigned long long word;
extern word word_add(word, word);
extern word word_max(word, word);
extern word word_xor(word, word);

word run_module(word a, word b) {
    return word_xor(word_add(a, b), word_max(a, b));
}
