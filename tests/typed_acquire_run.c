// The low word of every valid token is zero. Truncating the success
// comparison to 32 bits would turn successful acquisitions into failures.
typedef unsigned long long Handle;
extern Handle typed_acquire(Handle, unsigned);
static Handle closed;
static unsigned count;

Handle host_open(unsigned index) {
    return (Handle)index << 32;
}

void host_close(Handle h) {
    ++count;
    closed = h;
}

int main(void) {
    Handle old = 0x123400000000ULL;
    if (typed_acquire(old, 0) != old || count) return 1;
    if (typed_acquire(old, 1) != 0x100000000ULL || count != 1 || closed != old) return 2;
    Handle next = typed_acquire(0x100000000ULL, ~0u);
    if (next != 0xffffffff00000000ULL || count != 2 || closed != 0x100000000ULL) return 3;
    host_close(next);
    return 0;
}
