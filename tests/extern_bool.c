#include <stdint.h>

extern _Bool flag(_Bool, int64_t);
extern int64_t word(_Bool, int64_t);
extern _Bool negative(double);

uint8_t read_byte(uint8_t enabled, int64_t bits) {
    return enabled == 1 ? (uint8_t)bits : 0;
}

int32_t read_word(uint8_t enabled, int64_t bits) {
    return enabled == 1 ? (int32_t)bits : 0;
}

uint8_t below_zero(double x) {
    return x < 0 ? 128 : 0;
}

int main(void) {
    for (int i = -512; i <= 512; ++i) {
        if (flag(0, i) || flag(1, i) != ((uint8_t)i != 0)) return 1;
        if (word(0, i) || word(1, i) != i) return 2;
        if (negative(i) != (i < 0)) return 3;
    }
    return 0;
}
