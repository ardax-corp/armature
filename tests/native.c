#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t word;
typedef word (*callback)(word, word, word, word, word, word, word, word, word, word);
extern word run_module(word, word);
extern word invoke(word, word, word, word, word, word, word, word, callback);

static unsigned calls;
static word combine(word a, word b, word c, word d, word e, word f, word g, word h, word i, word j) {
    ++calls;
    return a + 2*b + 3*c + 5*d + 7*e + 11*f + 13*g + 17*h + 19*i + 23*j;
}

static int check_callback(word a, word b) {
    word sum = a + b;
    word v = combine(a,b,sum,a,b,a,b,a,sum,b) ^ sum;
    word expected = combine(v,a,b,sum,18,2,a,b,18,v) + v + 171;
    for (word i = 1; i <= 18; ++i) expected += sum ^ i;
    calls = 0;
    word actual = invoke(0, a, b, 3, 4, 5, 6, 7, combine);
    return calls == 3 && actual == expected;
}

extern uint64_t narrow(uint64_t *word, uint64_t value);

static int check_narrow(uint64_t x, uint64_t y) {
    uint64_t acc = x;
    const int64_t fields[] = {(int8_t)x, (uint8_t)x, (int16_t)x, (uint16_t)x};
    for (unsigned i = 0; i < 4; ++i) {
        acc = acc * 31 + (uint32_t)fields[i];
        acc = acc * 31 + (uint64_t)fields[i];
    }
    uint64_t updated = (x & ~UINT64_C(65535)) | (uint8_t)y | ((uint64_t)(uint8_t)acc << 8);
    uint64_t result = narrow(&x, y);
    return x == updated && result == (updated ^ (uint64_t)(int64_t)(int32_t)y) + acc;
}

extern uint64_t update_words(uint64_t *a, uint64_t *b);

static int check_memory(uint64_t x, uint64_t y) {
    for (unsigned i = 0; i < 4; ++i) {
        uint64_t words[] = {x, y, ~x, ~y};
        uint64_t expected[4];
        memcpy(expected, words, sizeof words);
        uint64_t original = expected[i];
        expected[i] += expected[0];
        expected[1] = original ^ expected[0];
        expected[2] = (expected[2] & 0xffffffff00000000ULL)
                    | ((uint32_t)expected[i] ^ 0xa5a5a5a5u);
        uint64_t result = update_words(&words[i], words);
        if (result != expected[1] || memcmp(words, expected, sizeof words)) return 0;
    }
    return 1;
}

extern word wide(word, word, word, word, word, word, word, word, word, word,
                 word, word, word, word, word, word, word, word, word, word);

static int check_wide(word a, word b) {
    word words[] = {a,b,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18};
    word n = b & 3;
    word hash = 0;
    for (unsigned i = 0; i < 19; ++i) hash = hash * 31 + words[(i+n)%19];
    return hash == wide(a,b,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,n);
}

extern uint64_t reduction(uint64_t a, uint64_t b);
extern uint64_t spill_loop(uint64_t a, uint64_t b);
extern uint64_t example(uint64_t a, uint64_t b);

extern uint64_t swaps(uint64_t a, uint64_t b);
extern uint64_t flow(uint64_t a, uint64_t b);

static uint64_t reference(uint64_t a, uint64_t b) {
    uint64_t x;
    if (a == b) x = 7;
    else if ((int64_t)a < (int64_t)b) x = 3 + (a < b);
    else x = a - b;
    do { x *= 2; } while (x & 15);
    return x;
}

extern uint32_t mix(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t);

static uint32_t mix_ref(uint64_t a, uint64_t b, uint32_t x, uint32_t y, uint32_t z, uint32_t k) {
    uint64_t sum = a + b;
    uint32_t low = sum * sum < a;
    uint32_t product = (x - y) * z;
    uint32_t sign = (int32_t)product < (int32_t)k;
    return (product - 19u) ^ (low - sign);
}

int main(void) {
    const uint64_t inputs[] = {0, 1, 2, UINT32_MAX, UINT64_MAX, 1ULL << 63, 0xabcdef0123456789ULL};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; ++i) {
        for (unsigned j = 0; j < sizeof inputs / sizeof *inputs; ++j) {
            uint64_t a = inputs[i], b = inputs[j];
            uint64_t mask = a | ((uint64_t)-17 & (UINT32_MAX ^ b));
            uint64_t expected = ((a + b * (0x123456789abcdef0ULL - mask)) * a) ^ b;
            uint32_t x = a, y = b, z = (a >> 32) + 3, k = b >> 32;
            if (!check_callback(a, b)) return 8;
            if (!check_narrow(a, b)) return 7;
            if (!check_memory(a, b)) return 6;
            if (run_module(a, b) != ((a + b) ^ (a > b ? a : b))) return 11;
            if (!check_wide(a, b)) return 10;
            if (reduction(a, b) != a * b - 36 * a - 666) return 4;
            uint64_t v = a, original;
            for (unsigned n = 0; n <= (b & 3); ++n) {
                uint64_t left = (b & 3) - n;
                original = v ^ (20 + left);
                v = original + 210 + 20 * left;
            }
            if (spill_loop(a, b) != (v ^ original)) return 5;
            if (swaps(a, b) != (a & 1 ? b : a + a - b)) return 3;
            if (mix(a, b, x, y, z, k) != mix_ref(a, b, x, y, z, k)) return 2;
            if (example(a, b) != expected || flow(a, b) != reference(a, b)) {
                fprintf(stderr, "mismatch at inputs %u, %u\n", i, j);
                return 1;
            }
        }
    }
    puts("native C ABI passed");
}
