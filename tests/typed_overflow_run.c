#include "typed_checked.h"

typedef unsigned long long Word;
extern void write_report(const Word *);

long long report(long long reason, long long site) {
    Word record[] = {1, reason, site};
    write_report(record);
    return 0;
}

#define MAXIMUM 9223372036854775807LL
#define MINIMUM (-MAXIMUM - 1)
int main(void) {
    if (typed_checked_combo(5, 2) != 3 || typed_checked_combo(5, -2) != -1) return 2;
    // The first sum wraps, the following signed addition must still check.
    if (typed_checked_wrapped(MAXIMUM, 1) != MINIMUM + 1) return 3;
    (void)TEST_CALL;
    return 1;
}
