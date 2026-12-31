// Exercise register alignment and both halves of a native C result.
typedef unsigned long long Word;
typedef unsigned __int128 Wide;
typedef Wide Callback(Word, Wide, Word);
extern Wide wide_wrap(Word, Wide, Word);
extern Wide wide_relay(Word, Wide, Word, Callback *);

Wide host_wide(Word a, Wide x, Word b) {
    return x + ((Wide)a << 64) + b;
}

static Wide subtract(Word a, Wide x, Word b) {
    return x - ((Wide)a << 64) - b;
}

int main(void) {
    Wide x = ((Wide)0x100000005ULL << 64) | ~0ULL;
    Wide y = (Wide)0x100000009ULL << 64;
    if (wide_wrap(3, x, 1) != y) return 1;
    if (wide_relay(3, x, 1, subtract) != subtract(1, y, 3)) return 2;
    return 0;
}
