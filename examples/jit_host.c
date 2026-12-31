// The host knows the exact C prototypes of the imports and entry points.
#include <stdint.h>
#include <string.h>

static int64_t twice(int64_t x) { return x * 2; }
static int64_t triple(int64_t x) { return x * 3; }

int64_t scale_address(int64_t factor) {
    return (int64_t)(intptr_t)(factor == 2 ? twice : triple);
}

int64_t invoke_word(int64_t address, int64_t x) {
    typedef int64_t (*Entry)(int64_t);
    return ((Entry)(intptr_t)address)(x);
}

// The mapping belongs to the loader. Copy the data during the borrow.
int64_t read_word(int64_t address) {
    int64_t value;
    memcpy(&value, (const void *)(intptr_t)address, sizeof value);
    return value;
}

void write_word(int64_t address, int64_t value) {
    memcpy((void *)(intptr_t)address, &value, sizeof value);
}

int64_t read_byte(int64_t address) {
    return *(const uint8_t *)(intptr_t)address;
}
