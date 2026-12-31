/* Exercise the real RV64 branch with deterministic Linux capability reports.
 * This test runs on a baseline machine and never executes a vector instruction. */
#include "linux_jit.h"

#include <assert.h>
#include <stdarg.h>
#include <sys/auxv.h>

static unsigned long hwcap;
static int control, queries;

unsigned long __wrap_getauxval(unsigned long key) {
    assert(key == AT_HWCAP);
    return hwcap;
}

int __wrap_prctl(int option, ...) {
    assert(option == 70);  /* PR_RISCV_V_GET_CONTROL */
    va_list args;
    va_start(args, option);
    for (int i = 0; i < 4; ++i) assert(va_arg(args, unsigned long) == 0);
    va_end(args);
    ++queries;
    return control;
}

int main(void) {
    assert(armature_jit_machine() == 243);
    const unsigned long v = 1UL << 21;
    control = 2;
    assert(!armature_jit_has_rvv());
    hwcap = ~v;
    assert(!armature_jit_has_rvv() && queries == 0);

    hwcap = v;
    control = -1;  /* Unknown kernel operation or restricted syscall. */
    assert(!armature_jit_has_rvv());
    /* NEXT and INHERIT never grant or revoke current-thread permission. */
    for (int inherit = 0; inherit <= 1; ++inherit) {
        for (int next = 0; next <= 2; ++next) {
            for (int current = 0; current <= 3; ++current) {
                control = (inherit << 4) | (next << 2) | current;
                assert(armature_jit_has_rvv() == (current == 2));
            }
        }
    }
    assert(queries == 25);
    return 0;
}
