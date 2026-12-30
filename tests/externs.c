#include <stdint.h>
#include <math.h>
#include <stdlib.h>

extern double weight(int64_t x, double y);

#ifdef STARTUP
extern void demo_init(void);
#endif

int main(void) {
#ifdef STARTUP
    demo_init();
#endif
    for (long x = -64; x <= 64; ++x) {
        double y = x / -8.0;
        if (weight(x, y) != (double)labs(x) + fabs(y)) return 1;
    }
    return 0;
}
