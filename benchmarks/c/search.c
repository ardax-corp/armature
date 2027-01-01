#include "workload.h"

U run(void *data, I n) {
    const unsigned char *text = data, *needle = text + 3840;
    I size = *(const I *)(text + 4088);
    U sum = 0;
    for (I i = 0; i + size <= n; i++) {
        I j = 0;
        while (j < size && text[i + j] == needle[j]) j++;
        if (j == size) sum = sum * 31 + i;
    }
    return sum;
}
