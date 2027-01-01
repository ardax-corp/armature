// The C signatures that native.coil needs: one import and one caller.
#include <stdint.h>

static int64_t hook(int64_t x) { return x + 1; }

int64_t client_hook(void) { return (int64_t)(intptr_t)hook; }

int64_t client_call(int64_t entry, int64_t x, int64_t y) {
    return ((int64_t (*)(int64_t, int64_t))(intptr_t)entry)(x, y);
}
