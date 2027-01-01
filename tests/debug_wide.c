// Use exact quotients so freestanding targets need no division runtime.
typedef unsigned __int128 wide;
typedef unsigned long long u64;
extern wide adjusted(u64, wide, wide);
static unsigned calls;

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
    return calls != 6;
}
