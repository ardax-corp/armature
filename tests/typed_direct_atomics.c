// Direct typed callers use I64 even on Windows, where C long is 32 bits.
typedef unsigned long long Word;
extern Word compare_word(Word *, Word, Word);
extern Word increment_word(Word *, Word);
extern Word publish_word(Word *, Word);

int main(void) {
    Word word = 0;
    Word high = 0xfedcba9876543210ULL;
    // The failed CAS differs only in the top half of the expected word.
    if (compare_word(&word, 0, high) != 0 || word != high) return 1;
    if (compare_word(&word, (unsigned)high, 9) != high || word != high) return 2;
    if (compare_word(&word, high, ~0ULL) != high || word != ~0ULL) return 3;
    if (increment_word(&word, 1) != ~0ULL || word != 0) return 4;
    if (increment_word(&word, high) != 0 || word != high) return 5;
    if (increment_word(&word, 0 - high) != high || word != 0) return 6;
    // publish_word discards the fetch-add result. Its effect must survive
    // both when the subsequent CAS succeeds and when it fails.
    if (publish_word(&word, high) != 1 || word != high) return 7;
    if (publish_word(&word, 0) != high + 1 || word != high + 1) return 8;
    return 0;
}
