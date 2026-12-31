// Raw Coil words and addresses are always 64 bits, including on Windows.
typedef unsigned long long Word;
typedef Word (*Exchange)(Word, Word);
extern Word exchange8(Word, Word);
extern Word exchange16(Word, Word);
extern Word exchange32(Word, Word);
extern Word exchange64(Word, Word);
extern Word read_after_write(Word, Word, Word);

static Word read_le(const unsigned char *p, unsigned size) {
    Word result = 0;
    for (unsigned i = 0; i < size; ++i) result |= (Word)p[i] << (8 * i);
    return result;
}

int main(void) {
    Exchange exchange[] = {exchange8, exchange16, exchange32, exchange64};
    unsigned char bytes[32];
    const Word word = 0xfedcba9876543210ULL;
    for (unsigned off = 8; off < 16; ++off) {
        Word ptr = (Word)(bytes + off);
        for (unsigned i = 0; i < 4; ++i) {
            unsigned size = 1u << i;
            for (unsigned j = 0; j < sizeof bytes; ++j) bytes[j] = 0x80 + j;
            Word old = read_le(bytes + off, size);
            if (exchange[i](ptr, word) != old) return 1;
            for (unsigned j = 0; j < sizeof bytes; ++j) {
                unsigned char expected = j >= off && j < off + size
                    ? word >> (8 * (j - off)) : 0x80 + j;
                if (bytes[j] != expected) return 2;
            }
        }
        // Exercise all partial overlaps in both directions. Reinitialize
        // before each invocation so a load moved before a store is visible.
        for (unsigned q = off - 4; q <= off + 8; ++q) {
            for (unsigned j = 0; j < sizeof bytes; ++j) bytes[j] = j;
            Word result = read_after_write(ptr, (Word)(bytes + q), word);
            if (read_le(bytes + off, 8) != word || result != read_le(bytes + q, 4)) return 3;
        }
    }
    return 0;
}
