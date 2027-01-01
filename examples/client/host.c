// A compiler in another language uses Armature like this. It needs only
// libarmature.so, armature.h, typed.h and, to run code, the Linux JIT calls.
//   host TARGET OUTPUT_DIRECTORY   write three objects
//   host --run                     compile and run a group in this process
#include "armature.h"
#include "typed.h"
#include "linux_jit.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int64_t)(sizeof(a) / sizeof((a)[0])))
#define OPTIMIZE 1
#define UNWIND_TABLES 2

// double scale_add(double x, double y, double z) { return x * y + z; }
static int64_t function[] = {
    ARM_TYPED_HEADER(1),
    ARM_F64, 3, ARM_F64, ARM_F64, ARM_F64,
    1, // block
    2, ARM_FMUL, 0, 1, ARM_FADD, 3, 2, ARM_RETURN, 4,
};

// int64_t gcd(int64_t a, int64_t b): a loop whose block takes (a, b).
static int64_t graph[] = {
    ARM_SCALAR_HEADER(1),
    ARM_I64, 2, ARM_I64, ARM_I64,
    4, // blocks, the first takes the function parameters
    0, ARM_JUMP, 1, 2, 0, 1,
    2, ARM_I64, ARM_I64, 2, ARM_CONST, ARM_I64, 0, ARM_EQ, 1, 2,
    ARM_BRANCH, 3, 3, 1, 0, 2, 2, 0, 1,
    2, ARM_I64, ARM_I64, 1, ARM_SREM, 0, 1, ARM_JUMP, 1, 2, 1, 2,
    1, ARM_I64, 0, ARM_RETURN, 0,
};

// int64_t sum_of_squares(int64_t x, int64_t y) calls square twice.
// int64_t apply(int64_t x) { return host_hook(square(x)); }
static int64_t several[] = {
    ARM_FFI_HEADER(3, 1),
    ARM_I64, 2, ARM_I64, ARM_I64, ARM_I64, 1, ARM_I64, ARM_I64, 1, ARM_I64, // definitions
    ARM_I64, 1, ARM_I64,                                                    // import
    1, 3, ARM_CALL, 1, 1, 0, ARM_CALL, 1, 1, 1, ARM_ADD, 2, 3, ARM_RETURN, 4,
    1, 1, ARM_MUL, 0, 0, ARM_RETURN, 1,
    1, 2, ARM_CALL, 1, 1, 0, ARM_CALL, 3, 1, 1, ARM_RETURN, 2,
};

static int fail(const char *what, const char *why) {
    fprintf(stderr, "%s: %s\n", what, why ? why : "unknown error");
    return 1;
}

static int write_object(const char *target, const char *directory, const char *file,
                        const char *symbols, int64_t *words, int64_t count) {
    static unsigned char bytes[1 << 16];
    coil_handle h = armature_compile_typed_v1(target, symbols, words, count,
                                              OPTIMIZE | UNWIND_TABLES);
    if (!h) return fail(file, coil_last_error());
    int status = 0;
    int64_t size = armature_size_v1(h);
    if (size == 0) {
        status = fail(file, armature_error_v1(h));
    } else if (armature_copy_v1(h, bytes, sizeof bytes) != size) {
        status = fail(file, "object does not fit the buffer");
    } else {
        char path[4096];
        int n = snprintf(path, sizeof path, "%s/%s", directory, file);
        FILE *out = n > 0 && n < (int)sizeof path ? fopen(path, "wb") : NULL;
        if (!out) {
            status = fail(file, "cannot open output");
        } else {
            size_t written = fwrite(bytes, 1, (size_t)size, out);
            if (fclose(out) || written != (size_t)size) status = fail(file, "cannot write output");
        }
    }
    coil_handle_release(h);
    return status;
}

// A malformed request gives a diagnostic and leaves the runtime usable.
static int check_error(const char *target) {
    int64_t bad[COUNT(function)];
    memcpy(bad, function, sizeof bad);
    bad[COUNT(bad) - 1] = 9; // return a value that does not exist
    coil_handle h = armature_compile_typed_v1(target, "bad", bad, COUNT(bad), 0);
    if (!h) return fail("bad", coil_last_error());
    const char *error = armature_error_v1(h);
    int ok = armature_size_v1(h) == 0 && error && *error;
    coil_handle_release(h);
    return ok ? 0 : fail("bad", "malformed input was accepted");
}

static int run(void) {
    const char *target = NULL;
    switch (armature_jit_machine()) {
    case 62: target = "x86_64"; break;
    case 183: target = "aarch64"; break;
    case 243: target = "riscv64"; break;
    default: return fail("run", "unsupported host");
    }
    // Closed text has no imports. The graph above needs none.
    coil_handle h = armature_compile_typed_group_v1(target, "gcd", graph, COUNT(graph), OPTIMIZE);
    if (!h) return fail("run", coil_last_error());
    int64_t page = armature_jit_page(), bytes = armature_size_v1(h), base = 0, size = 0;
    int status = 1;
    if (bytes <= 0) {
        fail("run", armature_error_v1(h));
    } else if (page > 0) {
        size = (bytes + page - 1) & -page;
        base = armature_jit_reserve(size);
        if (base > 0 && armature_copy_v1(h, (void *)(uintptr_t)base, bytes) == bytes &&
            armature_jit_publish(base, size, size, size) == 0) {
            int64_t (*gcd)(int64_t, int64_t) =
                (int64_t (*)(int64_t, int64_t))(uintptr_t)(base + armature_entry_offset_v1(h, 0));
            status = gcd(1071, 462) != 21 || gcd(7, 0) != 7;
        }
    }
    coil_handle_release(h);
    if (base > 0 && armature_jit_release(base, size) != 0) status = 1;
    return status ? fail("run", "wrong result or no executable memory") : 0;
}

int main(int argc, char **argv) {
    int running = argc == 2 && !strcmp(argv[1], "--run");
    if (!running && argc != 3) return fail("usage", "host TARGET DIRECTORY | host --run");
    coil_runtime *runtime = coil_runtime_new();
    if (!runtime) return fail("runtime", coil_last_error());
    int status;
    if (running) {
        status = run();
    } else {
        status = check_error(argv[1]) ||
                 write_object(argv[1], argv[2], "function.o", "scale_add",
                              function, COUNT(function)) ||
                 write_object(argv[1], argv[2], "graph.o", "gcd", graph, COUNT(graph)) ||
                 write_object(argv[1], argv[2], "several.o", "sum_of_squares,square,apply,host_hook",
                              several, COUNT(several));
    }
    if (coil_runtime_panicked(runtime)) status = fail("runtime", coil_last_error());
    coil_runtime_free(runtime);
    return status;
}
