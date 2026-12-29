#include <stdint.h>
#include <stdio.h>

extern uint64_t example(uint64_t a, uint64_t b);

int main(void) {
    const uint64_t inputs[] = {0, 1, 2, UINT32_MAX, UINT64_MAX, 1ULL << 63, 0xabcdef0123456789ULL};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; ++i) {
        for (unsigned j = 0; j < sizeof inputs / sizeof *inputs; ++j) {
            uint64_t a = inputs[i], b = inputs[j];
            uint64_t mask = a | ((uint64_t)-17 & (UINT32_MAX ^ b));
            uint64_t expected = ((a + b * (0x123456789abcdef0ULL - mask)) * a) ^ b;
            if (example(a, b) != expected) {
                fprintf(stderr, "mismatch at inputs %u, %u\n", i, j);
                return 1;
            }
        }
    }
    puts("native C ABI passed");
}
