#include <stdint.h>

// Expose addresses to GDB only for the duration of each entry borrow.
// The debugger keeps its own copies for checking unregistration.
volatile int64_t jit_test_addresses[2];

__attribute__((noinline)) int64_t jit_test_checkpoint(void) {
    return jit_test_addresses[0] != 0;
}

int64_t call_debug_entry(int64_t address, int64_t distance, int64_t value) {
    typedef int64_t (*Entry)(int64_t);
    jit_test_addresses[0] = address;
    jit_test_addresses[1] = address + distance;
    int64_t result = ((Entry)(intptr_t)address)(value);
    if (!jit_test_checkpoint()) result = 0;
    jit_test_addresses[0] = jit_test_addresses[1] = 0;
    return result;
}
