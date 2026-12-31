typedef unsigned long long Word;
extern Word exchange_word(Word *, Word);

#ifdef THREAD_CHECK
#include <pthread.h>

enum { THREADS = 4, COUNT = 10000 };
static Word shared, previous[THREADS][COUNT];
static unsigned char seen[THREADS * COUNT + 1];
static pthread_barrier_t start;

static void *worker(void *data) {
    unsigned id = *(unsigned *)data;
    pthread_barrier_wait(&start);
    for (unsigned i = 0; i < COUNT; ++i)
        previous[id][i] = exchange_word(&shared, 1 + id * COUNT + i);
    return 0;
}

// Every value written, plus the initial zero, must appear exactly once
// among the returned words and the final memory value.
static int contention(void) {
    pthread_t workers[THREADS];
    unsigned ids[THREADS];
    if (pthread_barrier_init(&start, 0, THREADS)) return 5;
    for (unsigned i = 0; i < THREADS; ++i) {
        ids[i] = i;
        if (pthread_create(&workers[i], 0, worker, &ids[i])) return 6;
    }
    for (unsigned i = 0; i < THREADS; ++i) {
        if (pthread_join(workers[i], 0)) return 7;
        for (unsigned j = 0; j < COUNT; ++j) {
            Word n = previous[i][j];
            if (n > THREADS * COUNT || seen[n]++) return 8;
        }
    }
    pthread_barrier_destroy(&start);
    if (!shared || shared > THREADS * COUNT || seen[shared]) return 9;
    return 0;
}
#endif

int main(void) {
    Word word = 0;
    Word high = 0xfedcba9876543210ULL;
    if (exchange_word(&word, high) != 0 || word != high) return 1;
    if (exchange_word(&word, high) != high || word != high) return 2;
    if (exchange_word(&word, ~0ULL) != high || word != ~0ULL) return 3;
    if (exchange_word(&word, 0) != ~0ULL || word != 0) return 4;
#ifdef THREAD_CHECK
    return contention();
#else
    return 0;
#endif
}
