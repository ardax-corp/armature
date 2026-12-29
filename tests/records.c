typedef __UINT64_TYPE__ word;

struct tag {
    _Bool active;
    short delta;
    unsigned value;
};
struct trio { unsigned char bytes[3]; };

extern struct tag apply_tag(word, word, word, word, word, word, word, word, struct tag);
extern struct trio reverse_trio(struct trio);

struct tag external_tag(word a, word b, word c, word d, word e, word f, word g, word h,
                        struct tag t) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7 || h != 8)
        return (struct tag){0, 0, 0};
    t.value ^= t.active ? 0xabcdef01u : 0x12345678u;
    t.delta = t.delta < 0 ? 13 : -19;
    return t;
}

int run_records(void) {
    for (unsigned i = 0; i < 8; ++i) {
        struct tag input = {i & 1, (i & 2) ? -32768 : 32767, (i & 4) ? 0xfffffff0u : 1};
        struct tag output = apply_tag(1, 2, 3, 4, 5, 6, 7, 8, input);
        int step = input.delta < 0 ? 13 : -19;
        unsigned expected = (input.value + input.delta) ^ (input.active ? 0x12345678u : 0xabcdef01u);
        if (output.active == input.active || output.delta != step) return __LINE__;
        if (output.value != expected + step) return __LINE__;
    }
    struct trio bytes = {{0xff, 0x80, 0x01}};
    struct trio answer = reverse_trio(bytes);
    if (answer.bytes[0] != 1 || answer.bytes[1] != 128 || answer.bytes[2] != 255)
        return __LINE__;
    return 0;
}

#ifdef NATIVE_TEST
int main(void) { return run_records(); }
#endif
