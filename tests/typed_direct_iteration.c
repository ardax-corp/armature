// Each visit must see the current index, including after the skipped site.
typedef long long Word;
extern Word repeated(Word);

int main(void) {
    if (repeated(-4294967292LL) != 0 || repeated(-1) != 0) return 1;
    Word total = 0;
    for (Word n = 0; n < 64; ++n) {
        if (repeated(n) != total) return 2;
        if (n != 2) total += n;
    }
    // A fixed-size frame must survive many iterations. The result exceeds
    // both signed and unsigned 32-bit ranges.
    if (repeated(100000) != 4999949998LL) return 3;
    if (repeated(4) != 4 || repeated(3) != 1) return 4;
    return 0;
}
