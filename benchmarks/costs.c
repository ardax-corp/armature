// Time one flat image from benchmarks/costs.coil on the build host.
// Arguments are IMAGE ENTRY DATA COUNT ROUNDS. DATA is the initial buffer
// of BUFFER bytes. Print the result and nanoseconds per call, then replace
// DATA with the final buffer. Every workload is idempotent, so later rounds
// must reproduce the first result and buffer.
#define _GNU_SOURCE
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#ifndef BUFFER
#define BUFFER 4096
#endif
enum { limit = BUFFER };
static _Alignas(64) unsigned char data[limit], first[limit];

static void fail(const char *what) {
    perror(what);
    exit(1);
}

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC_RAW, &t)) fail("clock_gettime");
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}

int main(int argc, char **argv) {
    if (argc != 6) {
        fputs("expected IMAGE ENTRY DATA COUNT ROUNDS\n", stderr);
        return 2;
    }
    FILE *file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END)) fail(argv[1]);
    long size = ftell(file);
    if (size <= 0) fail(argv[1]);
    rewind(file);
    // The linker placed the image at a fixed address, clear of a PIE host.
    void *base = mmap((void *)0x40000000, (size_t)size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (base != (void *)0x40000000) fail("mmap");
    if (fread(base, 1, (size_t)size, file) != (size_t)size) fail("read image");
    fclose(file);
    if (mprotect(base, (size_t)size, PROT_READ | PROT_EXEC)) fail("mprotect");
    __builtin___clear_cache((char *)base, (char *)base + size);

    file = fopen(argv[3], "rb");
    if (!file || fread(data, 1, limit, file) != limit) fail(argv[3]);
    fclose(file);
    int64_t (*run)(void *, int64_t);
    void *entry = (char *)base + strtol(argv[2], NULL, 10);
    memcpy(&run, &entry, sizeof run);
    int64_t count = strtoll(argv[4], NULL, 10);
    long rounds = strtol(argv[5], NULL, 10);
    if (rounds < 1) return 2;

    int64_t result = run(data, count), check = 0;
    memcpy(first, data, limit);
    uint64_t start = now();
    for (long i = 0; i < rounds; ++i) check |= run(data, count) ^ result;
    uint64_t elapsed = now() - start;
    if (check || memcmp(first, data, limit)) {
        fputs("repeated calls changed the result\n", stderr);
        return 1;
    }
    file = fopen(argv[3], "wb");
    if (!file || fwrite(data, 1, limit, file) != limit || fclose(file)) fail(argv[3]);
    printf("%" PRId64 " %.3f\n", result, (double)elapsed / (double)rounds);
}
