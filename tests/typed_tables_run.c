// Freestanding Linux harness. Verify exported payloads and generated loads.
typedef unsigned long long Word;
extern const Word lookup_bits[3], scale_bits[2];
extern Word lookup(Word);
extern double scale(double);

Word host_offset(Word i) { return i * sizeof(Word); }

int main(void) {
    const Word expected[] = {1ULL << 63, 0x1122334455667788ULL, (Word)-19};
    for (unsigned i = 0; i < 3; ++i) {
        if (lookup_bits[i] != expected[i] || lookup(i) != expected[i]) return i + 1;
    }
    if (scale_bits[0] != 1ULL << 63 || scale_bits[1] != 0x3ff8000000000000ULL) return 4;
    if (scale(-3.5) != -5.25 || scale(2.0) != 3.0) return 5;
    return 0;
}
