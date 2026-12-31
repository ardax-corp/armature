// Raw Coil words and addresses are always 64 bits, including on Windows.
typedef unsigned long long Word;
typedef Word (*Exchange)(Word, Word);
extern Word exchange8(Word, Word);
extern Word exchange16(Word, Word);
extern Word exchange32(Word, Word);
extern Word exchange64(Word, Word);
extern Word read_after_write(Word, Word, Word);
extern long long move_range(Word, Word, long long);
extern long long move_twice(Word, Word, long long);

static Word read_le(const unsigned char *p, unsigned size) {
    Word result = 0;
    for (unsigned i = 0; i < size; ++i) result |= (Word)p[i] << (8 * i);
    return result;
}

static int check_moves(void) {
    // No address may be touched for a nonpositive count.
    const long long min = -9223372036854775807LL - 1;
    if (move_range(0, 1, 0) || move_range(1, 0, min) != min) return 4;
    unsigned char buf[96];
    for (int src = 8; src < 24; ++src) {
        for (int dst = 8; dst < 24; ++dst) {
            Word from = (Word)(buf + src), to = (Word)(buf + dst);
            for (int n = -1; n <= 65; ++n) {
                for (int i = 0; i < 96; ++i) buf[i] = 128 + i;
                if (move_range(to, from, n) != n) return 5;
                for (int i = 0; i < 96; ++i) {
                    int original = i >= dst && i < dst + n ? src + i - dst : i;
                    if (buf[i] != 128 + original) return 6;
                    buf[i] = 128 + i;
                }
                // A second move in reverse restores the source interval.
                // Live values across the two moves include the prior byte.
                long long sum = move_twice(to, from, n);
                for (int i = 0; i < 96; ++i) {
                    int original = i >= dst && i < dst + n ? src + i - dst : i;
                    if (i >= src && i < src + n) original = i;
                    if (buf[i] != 128 + original) return 7;
                }
                if (sum != 128 + src + buf[dst]) return 8;
            }
        }
    }
    return 0;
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
    return check_moves();
}
