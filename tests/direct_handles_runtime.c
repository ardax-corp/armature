// Single-threaded mixed-link fixture. Only the test bridge knows Coil's ABI.
#include <stdio.h>
extern long coil_native_rc(long, long, long);
extern long coil_native_len(long);

long direct_context;
static int retains, releases, lengths;

long test_retain(long word) {
    ++retains;
    coil_native_rc(direct_context, word, 0);
    return word;
}

void test_release(long word) {
    ++releases;
    coil_native_rc(direct_context, word, 1);
}

long test_length(long word) {
    ++lengths;
    return coil_native_len(word);
}

__attribute__((destructor)) static void report(void) {
    fprintf(stderr, "retains %d releases %d lengths %d\n", retains, releases, lengths);
}
