#include <stdint.h>

extern int64_t send_event(int64_t, double);
static int sequence;
static int64_t value;
static double amount;

void observe(int64_t n, double x) {
    value = n;
    amount = x;
    sequence = sequence == 0 ? 1 : -1;
}

void signal_done(void) {
    sequence = sequence == 1 ? 2 : -1;
}

int main(void) {
    for (int64_t n = -128; n <= 128; ++n) {
        sequence = 0;
        double x = n / -8.0;
        if (send_event(n, x) != n) return 1;
        if (sequence != 2 || value != n || amount != x) return 2;
    }
    return 0;
}
