// Confirm a real exception can leave a C++ callback through both generated
// frames. The generated functions have no language-specific cleanup actions.
#include <cassert>
#include <cstdio>

extern "C" long call_if(int, long);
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
    std::puts("C++ exception crossed two generated frames");
}
