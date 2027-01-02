#include "workload.h"

U run(void *data, I n) {
    const unsigned char *at = data;
    const U *memory = (const U *)(at + 1024);
    U r[8];
    r[0] = n;
    for (int j = 1; j < 8; j++) r[j] = memory[j];
    for (;; at += 4) {
        switch (at[0]) {
        case 1: r[at[1]] = r[at[2]] + r[at[3]]; break;
        case 2: r[at[1]] = r[at[2]] - r[at[3]]; break;
        case 3: r[at[1]] = r[at[2]] * r[at[3]]; break;
        case 4: r[at[1]] = r[at[2]] ^ r[at[3]]; break;
        case 5: r[at[1]] = r[at[2]] >> (signed char)at[3]; break;
        case 6: r[at[1]] = r[at[2]] + (signed char)at[3]; break;
        case 7:
            if (r[at[1]]) at += (signed char)at[3] * 4 - 4;
            break;
        case 8: r[at[1]] = memory[r[at[2]] & 63]; break;
        default: return r[at[1]];
        }
    }
}
