// The public functions below come from testing/emit_atomics.coil. Every
// operation goes through its generated call to the target runtime object.
extern long compare_word(long p, long expected, long desired);
extern long increment_word(long p, long delta);
extern long publish_word(long p, long value);

static int check_words(void) {
    long word = 0;
    long p = (long)&word;
    if (publish_word(p, -1) != 1 || word != -1) return 1;
    if (compare_word(p, 0, 9) != -1 || word != -1) return 2;
    if (compare_word(p, -1, 0) != -1 || word != 0) return 3;
    long max = 0x7fffffffffffffffL, min = -max - 1;
    if (increment_word(p, max) != 0 || word != max) return 4;
    if (increment_word(p, 1) != max || word != min) return 5;
    if (increment_word(p, -1) != min || word != max) return 6;
    if (compare_word(p, max, max) != max || word != max) return 7;
    return 0;
}

#ifdef CROSS_ENTRY
int check(void) { return check_words(); }
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall check\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl check\nmov x8,#93\nsvc #0\n");
#endif
#else
#include <pthread.h>
#include <stdatomic.h>

enum { THREADS = 4, COUNT = 10000 };
static _Atomic long tickets, counter;
static long results[THREADS][COUNT];
static unsigned char seen[THREADS * COUNT];
static pthread_barrier_t start;

static void *worker(void *data) {
    long *row = data;
    pthread_barrier_wait(&start);
    for (int i = 0; i < COUNT; i++) {
        row[i] = increment_word((long)&tickets, 1);
        long old = atomic_load_explicit(&counter, memory_order_relaxed);
        for (;;) {
            long actual = compare_word((long)&counter, old, old + 1);
            if (actual == old) break;
            old = actual;
        }
    }
    return NULL;
}

// Both threads increment their own word and observe the other through a
// failed compare-exchange. A single total order cannot give both readers 0.
enum { ROUNDS = 2000 };
static _Atomic long words[ROUNDS][2];
static long observed[2][ROUNDS];

static void *ordering(void *data) {
    long *row = data;
    int side = row == observed[1];
    for (int i = 0; i < ROUNDS; i++) {
        pthread_barrier_wait(&start);
        increment_word((long)&words[i][side], 1);
        row[i] = compare_word((long)&words[i][1 - side], -1, 7);
    }
    return NULL;
}

int main(void) {
    int code = check_words();
    if (code) return code;
    pthread_t workers[THREADS];
    if (pthread_barrier_init(&start, NULL, THREADS)) return 8;
    for (int i = 0; i < THREADS; i++)
        if (pthread_create(&workers[i], NULL, worker, results[i])) return 9;
    for (int i = 0; i < THREADS; i++) {
        if (pthread_join(workers[i], NULL)) return 10;
        for (int j = 0; j < COUNT; j++) {
            long n = results[i][j];
            if (n < 0 || n >= THREADS * COUNT || seen[n]++) return 11;
        }
    }
    pthread_barrier_destroy(&start);
    if (tickets != THREADS * COUNT || counter != THREADS * COUNT) return 12;
    if (pthread_barrier_init(&start, NULL, 2)) return 13;
    for (int i = 0; i < 2; i++)
        if (pthread_create(&workers[i], NULL, ordering, observed[i])) return 14;
    for (int i = 0; i < 2; i++)
        if (pthread_join(workers[i], NULL)) return 15;
    pthread_barrier_destroy(&start);
    for (int i = 0; i < ROUNDS; i++)
        if (!observed[0][i] && !observed[1][i]) return 16;
    return 0;
}
#endif
