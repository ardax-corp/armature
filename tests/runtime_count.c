// GNU ld wraps the undefined reference in Armature's object. Calls
// inside the toolkit object already have a definition and bypass this.
#include <stdio.h>
#include <stdlib.h>

static unsigned retains, releases;
extern long __real_coil_native_rc(long ctx, long word, long how);

long __wrap_coil_native_rc(long ctx, long word, long how) {
    if (!ctx || !word || (how != 0 && how != 1)) abort();
    if (how == 0) ++retains;
    else ++releases;
    return __real_coil_native_rc(ctx, word, how);
}

__attribute__((destructor)) static void report(void) {
    fprintf(stderr, "Armature retains %u releases %u\n", retains, releases);
}
