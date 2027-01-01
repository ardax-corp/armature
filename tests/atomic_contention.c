// All six helpers on one shared cache line, with four threads. Linked
// statically so the same test runs on AArch64 and RV64 under QEMU.
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t Word;
extern Word compare_word(Word *, Word, Word);
extern Word add_word(Word *, Word);
extern Word exchange_word(Word *, Word);
extern Word fetch_and_word(Word *, Word);
extern Word fetch_or_word(Word *, Word);
extern Word fetch_xor_word(Word *, Word);

enum { THREADS = 4, COUNT = 20000, TOTAL = THREADS * COUNT };
static pthread_barrier_t start;

// Every eight-byte alignment inside a line, and the words on both sides of
// a page boundary. Neighbors must keep their value on success and failure.
static _Alignas(4096) Word pages[1024];

static void check_slot(unsigned at) {
    const Word a = 0x8123456789abcdefULL, b = 0x7edcba9876543210ULL;
    memset(pages, 0x5a, sizeof pages);
    Word *p = &pages[at];
    *p = a;
    assert(compare_word(p, b, 1) == a && *p == a);
    // A mismatch in either half alone must fail.
    assert(compare_word(p, a ^ 1, 1) == a && compare_word(p, a ^ (1ULL << 63), 1) == a && *p == a);
    assert(compare_word(p, a, b) == a && *p == b);
    assert(exchange_word(p, a) == b && *p == a);
    assert(add_word(p, b) == a && *p == UINT64_MAX);
    assert(add_word(p, 1) == UINT64_MAX && *p == 0);
    assert(add_word(p, UINT64_MAX) == 0 && *p == UINT64_MAX);
    assert(fetch_and_word(p, a) == UINT64_MAX && *p == a);
    assert(fetch_or_word(p, b) == a && *p == UINT64_MAX);
    assert(fetch_xor_word(p, a) == UINT64_MAX && *p == ~a);
    *p = 0x5a5a5a5a5a5a5a5aULL;
    for (unsigned i = 0; i < 1024; ++i) assert(pages[i] == 0x5a5a5a5a5a5a5a5aULL);
}

// The words used by every thread share a line with one word per thread
// that only its owner writes, using ordinary stores.
static _Alignas(64) struct {
    Word tickets, counter, swapped, bits, own[THREADS];
} line;

struct Log { Word add[COUNT], cas[COUNT], swap[COUNT]; };
static struct Log logs[THREADS];
static unsigned char seen[3][TOTAL + 1];

static void *contend(void *arg) {
    unsigned id = (unsigned)(uintptr_t)arg;
    struct Log *log = &logs[id];
    const Word mine = 0xffULL << (id * 16);
    pthread_barrier_wait(&start);
    for (unsigned i = 0; i < COUNT; ++i) {
        volatile Word *own = &line.own[id];
        *own = i;
        log->add[i] = add_word(&line.tickets, 1);
        // A failed comparison must report a value some thread stored,
        // and a success the exact value it replaced.
        Word old = 0;
        for (;;) {
            Word actual = compare_word(&line.counter, old, old + 1);
            if (actual == old) break;
            assert(actual > old && actual <= TOTAL);
            old = actual;
        }
        log->cas[i] = old;
        log->swap[i] = exchange_word(&line.swapped, 1 + id * COUNT + i);
        // Set, flip and clear this thread's byte. The others share the word.
        assert((fetch_or_word(&line.bits, mine) & mine) == 0);
        assert((fetch_xor_word(&line.bits, mine & (0x0f0fULL << (id * 16))) & mine) == mine);
        assert((fetch_and_word(&line.bits, ~mine) & mine) == (mine & (0xf0f0ULL << (id * 16))));
        assert(*own == i);
    }
    return NULL;
}

// Publish ordinary data with a lock built from the helpers.
static Word lock, guarded[2];

static void *locked(void *arg) {
    (void)arg;
    pthread_barrier_wait(&start);
    for (unsigned i = 0; i < COUNT; ++i) {
        while (compare_word(&lock, 0, 1)) sched_yield();
        Word n = guarded[0];
        assert(guarded[1] == ~n);
        guarded[0] = n + 1;
        guarded[1] = ~(n + 1);
        assert(exchange_word(&lock, 0) == 1);
    }
    return NULL;
}

// Each thread updates its own word, then reads the other one through a
// failing compare. Both reading zero contradicts a single total order.
enum { ROUNDS = 2000 };
static Word flags[ROUNDS][2], reads[2][ROUNDS];

static void *ordering(void *arg) {
    unsigned id = (unsigned)(uintptr_t)arg;
    for (unsigned i = 0; i < ROUNDS; ++i) {
        pthread_barrier_wait(&start);
        switch (i % 4) {
        case 0: add_word(&flags[i][id], 1); break;
        case 1: exchange_word(&flags[i][id], 1); break;
        case 2: fetch_or_word(&flags[i][id], 1); break;
        default: fetch_xor_word(&flags[i][id], 1); break;
        }
        reads[id][i] = compare_word(&flags[i][1 - id], UINT64_MAX, 7);
    }
    return NULL;
}

static void run(void *(*body)(void *), unsigned count) {
    pthread_t threads[THREADS];
    assert(!pthread_barrier_init(&start, NULL, count));
    for (unsigned i = 0; i < count; ++i)
        assert(!pthread_create(&threads[i], NULL, body, (void *)(uintptr_t)i));
    for (unsigned i = 0; i < count; ++i) assert(!pthread_join(threads[i], NULL));
    pthread_barrier_destroy(&start);
}

static void once(unsigned kind, Word value) {
    assert(value <= TOTAL && !seen[kind][value]);
    seen[kind][value] = 1;
}

int main(void) {
    for (unsigned i = 0; i < 9; ++i) check_slot(i);
    check_slot(511);
    check_slot(512);
    check_slot(1023);

    run(contend, THREADS);
    assert(line.tickets == TOTAL && line.counter == TOTAL && line.bits == 0);
    // Increments return 0 to TOTAL - 1 once each. Exchanges return the
    // initial zero and every stored value except the one left in memory.
    for (unsigned t = 0; t < THREADS; ++t) {
        for (unsigned i = 0; i < COUNT; ++i) {
            once(0, logs[t].add[i]);
            once(1, logs[t].cas[i]);
            once(2, logs[t].swap[i]);
        }
    }
    assert(!seen[0][TOTAL] && !seen[1][TOTAL]);
    once(2, line.swapped);

    guarded[1] = ~0ULL;
    run(locked, THREADS);
    assert(!lock && guarded[0] == TOTAL && guarded[1] == ~(Word)TOTAL);

    run(ordering, 2);
    for (unsigned i = 0; i < ROUNDS; ++i) assert(reads[0][i] || reads[1][i]);
    puts("Atomic contention passed");
    return 0;
}
