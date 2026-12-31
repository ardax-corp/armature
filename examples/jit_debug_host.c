#include <stdint.h>

// Expose addresses to GDB only during the nested code and data borrows.
// The debugger keeps its own copies for checking unregistration.
volatile int64_t jit_test_addresses[4];

__attribute__((noinline)) int64_t jit_test_checkpoint(void) {
    return jit_test_addresses[0] != 0;
}

int64_t call_debug_entry(int64_t address, int64_t distance, int64_t one, int64_t last, int64_t value) {
    typedef int64_t (*Entry)(int64_t);
    jit_test_addresses[0] = address;
    jit_test_addresses[1] = address + distance;
    jit_test_addresses[2] = one;
    jit_test_addresses[3] = last;
    int64_t result = ((Entry)(intptr_t)address)(value);
    if (!jit_test_checkpoint()) result = 0;
    for (int i = 0; i < 4; ++i) jit_test_addresses[i] = 0;
    return result;
}
