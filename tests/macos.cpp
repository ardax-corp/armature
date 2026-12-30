#include <cassert>
#include <cstdint>
#include <cstdio>

using word = uint64_t;
extern "C" {
#include "static_data.h"
}

extern "C" uint64_t combine(uint64_t a, uint64_t b);
static bool fail;
static int cleaned;

struct Guard {
    ~Guard() { ++cleaned; }
};

extern "C" uint64_t adjust(uint64_t a, uint64_t b) {
    if (fail) {
        Guard guard;
        throw a;
    }
    return 3 * a + (b ^ 13);
}

int main() {
    assert(check_storage());
    for (uint64_t a = 0; a < 256; ++a) {
        uint64_t b = ~a;
        assert(combine(a, b) == 3 * (3 * a + (b ^ 13) + b) + (a ^ 13));
    }
    fail = true;
    try {
        Guard guard;
        combine(41, 7);
        return 1;
    } catch (uint64_t n) {
        assert(n == 41 && cleaned == 2);
    }
    std::puts("Mach-O calls and C++ exception propagation passed");
}
