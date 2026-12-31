// Freestanding typed 1.26 calls, including a choice spanning two words.
typedef unsigned long long Word;
typedef union { unsigned bits; float value; } Single;
extern float pick_float(unsigned, float, float);
extern _Bool pick_flag(_Bool, _Bool, _Bool);
extern unsigned pick_word(unsigned, unsigned, unsigned);
extern Word pick_both(_Bool, Word, Word, Word, Word);

int main(void) {
    Single a = {.bits = 0x7fc00042}, b = {.bits = 0x80000000};
    const unsigned conditions[] = {0, 1, 2, 0x80000000, ~0u};
    for (unsigned i = 0; i < sizeof conditions / sizeof *conditions; ++i) {
        unsigned c = conditions[i];
        Single result = {.value = pick_float(c, a.value, b.value)};
        if (result.bits != (c ? a.bits : b.bits)) return 1;
        if (pick_flag(c, 0, 1) != !c) return 2;
        if (pick_word(c, 4, 9) != (c ? 4u : 9u)) return 3;
        if (pick_both(c, 1, 2, 4, 8) != (c ? 3u : 12u)) return 4;
    }
    return 0;
}
