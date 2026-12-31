// Standalone producer for the public typed C API. Each definition starts
// with two independently owned references and a borrow between them.
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
#define SIGNATURE ARM_I64, 5, ARM_OWNER, ARM_BORROW, ARM_OWNER, ARM_I64, ARM_I64
#define ACQUIRE ARM_CALL, 4, 1, 0
#define DROP(id) ARM_CALL, 6, 1, (id)
#define GUARD(op, site) \
    1, 6, ACQUIRE, ARM_CHECKED, op, 3, 4, site, 7, \
    ARM_CALL, 5, 5, 0, 1, 2, 5, 6, DROP(0), DROP(2), DROP(5), ARM_RETURN, 7

static const char names[] = "guard_add,guard_bounds,guard_power,guard_chain,"
                            "acquire_ref,observe_refs,release_ref,report_guard";
static int64_t program[] = {
    ARM_GUARD_CLEANUP_HEADER(4, 4, 6),
    SIGNATURE, SIGNATURE, SIGNATURE, SIGNATURE,
    ARM_OWNER, 1, ARM_BORROW,
    ARM_I64, 5, ARM_BORROW, ARM_BORROW, ARM_BORROW, ARM_BORROW, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    ARM_I64, 2, ARM_I64, ARM_I64,
    GUARD(ARM_ADD, 0x100000001LL),
    GUARD(ARM_BOUNDS, 0x100000002LL),
    GUARD(ARM_IPOW, 0x100000003LL),
    // The same reporter sees three different sets of owners. The second
    // check follows an explicit drop. The last follows a fresh acquisition.
    1, 7,
    ARM_CHECKED, ARM_ADD, 3, 4, 401, 7, DROP(2),
    ARM_CHECKED, ARM_BOUNDS, 5, 4, 402, 7, ACQUIRE,
    ARM_CHECKED, ARM_IPOW, 7, 4, 403, 7, DROP(0), DROP(8), ARM_RETURN, 9,
};

static const char locations[] =
    "0\t59\t110\t3\tguards.coil\n"
    "1\t93\t120\t3\tguards.coil\n"
    "2\t127\t130\t3\tguards.coil\n"
    "3\t157\t140\t3\tguards.coil\n"
    "3\t167\t141\t3\tguards.coil\n"
    "3\t177\t142\t3\tguards.coil\n";

static void reject(int pos, int64_t value, int flags, const char *why) {
    int64_t saved = program[pos];
    program[pos] = value;
    coil_handle h = armature_compile_typed_v1("x86_64", names, program, COUNT(program), flags);
    program[pos] = saved;
    assert(h && !armature_size_v1(h));
    const char *error = armature_error_v1(h);
    if (!error || !strstr(error, why)) {
        fprintf(stderr, "expected %s, got %s\n", why, error ? error : "(null)");
        abort();
    }
    assert(coil_handle_release(h));
}

int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    int flags = atoi(argv[2]);
    assert(flags == 2 || flags == 3);
    program[3] |= ARM_FEATURE_POWER | ARM_FEATURE_BOUNDS;
    assert(program[59] == ARM_CHECKED && program[93] == ARM_CHECKED && program[127] == ARM_CHECKED);
    assert(program[157] == ARM_CHECKED && program[167] == ARM_CHECKED && program[177] == ARM_CHECKED);
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    if (!strcmp(argv[1], "x86_64") && argc == 3) {
        reject(2, 24, flags, "1.25");
        reject(3, program[3] & ~ARM_FEATURE_CHECKED, flags, "guard cleanup");
        reject(3, program[3] & ~ARM_FEATURE_CLEANUP, flags, "guard cleanup");
        reject(3, program[3] & ~ARM_FEATURE_HANDLES, flags, "ARM_FEATURE_HANDLES");
        reject(3, program[3] & ~ARM_FEATURE_GUARD_CLEANUP, flags, "no live owners");
        reject(3, program[3], flags & 1, "unwind tables");
        reject(51, ARM_BORROW, flags, "scalar reporter");
    }
    coil_handle h = argc == 3
        ? armature_compile_typed_v1(argv[1], names, program, COUNT(program), flags)
        : armature_compile_typed_debug_v1(argv[1], names, program, COUNT(program), flags, locations);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s flags=%d: %s\n", argv[1], flags, armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(rt));
    coil_runtime_free(rt);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}
