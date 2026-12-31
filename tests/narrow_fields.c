// Independent arithmetic checks. Avoid signed truncation of out-of-range inputs.
typedef unsigned long long u64;
typedef long long i64;
typedef int check(u64, unsigned, float, int);
extern check stack_fields, ssa_fields, stack_call, ssa_call;
static u64 first;
static unsigned second;
static float value;
static int replace, calls;

int observe(u64 a, unsigned b) {
    ++calls;
    return a == first && b == second ? 19 : 0;
}

int inspect_fields(int status, int a, u64 b, i64 c, unsigned d, float v) {
    ++calls;
    int tag = replace ? 128 : (int)(first & 255);
    int count = replace ? 32769 : (int)(second & 65535);
    return status == 19 && a == (tag ^ 128) - 128 && b == (unsigned)tag &&
           c == (count ^ 32768) - 32768 && d == (unsigned)count && v == value;
}

int main(void) {
    for (unsigned i = 0; i < 65536; ++i) {
        first = 0xfedcba9876540000ULL | i;
        second = 0xdead0000U | i;
        value = (float)i * 0.125f;
        replace = calls = 0;
        if (!stack_call(first, second, value, 0) || calls != 2) return 3;
        if (!ssa_call(first, second, value, 0) || calls != 4) return 4;
        for (replace = 0; replace <= 1; ++replace) {
            calls = 0;
            if (!stack_fields(first, second, value, replace) || calls != 2) return 1;
            if (!ssa_fields(first, second, value, replace) || calls != 4) return 2;
        }
    }
    return 0;
}
