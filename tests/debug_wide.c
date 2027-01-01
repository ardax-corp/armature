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
    // The C callback and its generated caller each add the same bias.
    if (adjusted(3, high * 7 + 5, 7) != high + 6) return 1;
    if (adjusted(9, high * 13 + 1, high) != 31) return 2;
    if (adjusted(4, 1, high) != 8) return 3;
    if (adjusted(1, all, 1) != 1) return 4;
    if (adjusted((u64)1 << 63, 0, 1) != ((wide)1 << 64)) return 5;
    return calls != 5;
}
