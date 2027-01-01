// Confirm a real exception can leave a C++ callback through the generated
// caller, a relocated assembly stub and the outer branch or loop.
#include <cassert>
#include <cstdio>

extern "C" long call_if(int, long);
extern "C" long repeat_value(int, long, long, long);
static int cleanups;

struct Guard {
    ~Guard() { ++cleanups; }
};

extern "C" long inspect_stack(long, long, long, long, long, long, long, long, long *slot) {
    Guard guard;
    throw *slot;
}

int main() {
    try {
        Guard guard;
        call_if(1, 123);
        return 1;
    } catch (long value) {
        assert(value == 123 && cleanups == 2);
    }
    try {
        Guard guard;
        repeat_value(3, 5, 8, 456);
        return 2;
    } catch (long value) {
        assert(value == 456 && cleanups == 4);
    }
    std::puts("C++ exceptions crossed the stub and generated branch and loop frames");
}
