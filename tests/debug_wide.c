// Use exact quotients so freestanding targets need no division runtime.
typedef unsigned __int128 wide;
typedef unsigned long long u64;
extern wide adjusted(u64, wide, wide);
extern u64 preserve(int *, int *);
static unsigned calls;

// Break here after the old vector has disappeared from its input buffer.
__attribute__((noinline)) u64 after_overwrite(volatile int *source) {
    return source[0] == 0 && source[1] == 0 && source[2] == 0 && source[3] == 0;
}

u64 overwrite(int *source) {
    for (int i = 0; i < 4; ++i) source[i] = 0;
    // Keep overwrite on the stack so the test also walks a C frame.
    return 41 + after_overwrite(source);
}

wide adjust(u64 bias, wide q) {
    ++calls;
    return q + bias;
}

int main(void) {
    wide high = (wide)1 << 83;
    wide all = ~(wide)0;
    // GDB checks both words of each quotient in the suspended caller.
    wide first = high + 0xabc;
    wide second = ((wide)1 << 127) + ((wide)1 << 64) + 0xff;
    // The C callback and its generated caller each add quotient and bias.
    if (adjusted(3, first * 7 + 5, 7) != 2 * (first + 3)) return 1;
    if (adjusted(9, second, 1) != 2 * (second + 9)) return 2;
    if (adjusted(4, 1, high) != 8) return 3;
    if (adjusted(1, all, 1) != 0) return 4;
    if (adjusted((u64)1 << 63, 0, 1) != ((wide)1 << 64)) return 5;
    if (adjusted(9, high * 13 + 1, high) != 44) return 6;
    if (calls != 6) return 7;

    // Each half contains a negative lane. A reload after overwrite would
    // return zeroes even when the debugger showed the right input.
    const int expected[4] = {-17, 123456789, -2147483647 - 1, 2147483647};
    _Alignas(16) int source[4], output[4];
    for (int i = 0; i < 4; ++i) source[i] = expected[i];
    if (preserve(source, output) != 42) return 8;
    for (int i = 0; i < 4; ++i) {
        if (source[i] != 0 || output[i] != expected[i]) return 9;
    }
    return 0;
}
