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
    (void)TEST_CALL;
    return 1;
}
