#include "workload.h"

U run(void *data, I n) {
    const unsigned char *at = data, *end = at + n;
    U sum = 0;
    while (at < end) {
        U first = *at, value = 0, negative = 0;
        if (first == '-') {
            negative = 1;
            at++;
        } else if (first - '0' > 9) {
            at++;
            continue;
        }
        while (at < end) {
            U digit = *at - (U)'0';
            if (digit > 9) break;
            value = value * 10 + digit;
            at++;
        }
        if (negative) value = -value;
        sum = sum * 31 ^ value;
    }
    return sum;
}
