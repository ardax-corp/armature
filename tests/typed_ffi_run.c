// Fixed C calls in both directions. No target C library required.
typedef long long Word;
typedef double (*Combine)(Word, float, double, _Bool);
typedef void (*Record)(Word);

extern double typed_relay(Combine, Word, float, double, _Bool);
extern void typed_notify(Record, Word);
extern Word typed_unit(Word);
extern double typed_stack(Word, double);
extern _Bool typed_test(float);

static int count;
static Word events[4];

void host_record(Word value) {
    if (count < 4) events[count] = value;
    ++count;
}

static void record_negative(Word value) {
    host_record(-value);
}

double host_combine(Word a, float b, double c, _Bool d) {
    return d ? a + b - c : a - b + c;
}

static double combine(Word a, float b, double c, _Bool d) {
    return a * 2 + b * 3 + c * 4 + d;
}

_Bool host_test(float x) {
    return x < 0;
}

double host_stack(Word a, double b, Word c, double d, Word e, double f,
                  Word g, double h, Word i, double j, Word k, double l,
                  Word m, double n, Word o, double p, Word q, double r) {
    return a + b + c + d + e + f + g + h + i + j + k + l + m + n + o + p + q + r;
}

int main(void) {
    for (int i = -16; i <= 16; ++i) {
        float b = i * 0.125f;
        double c = i * 0.25;
        _Bool d = i & 1;
        double first = host_combine(i, b, c, d);
        if (typed_relay(combine, i, b, c, d) != combine(i, b, first, d)) return 1;
        if (typed_test(b) != (i < 0)) return 2;
        if (typed_stack(i, c) != 9 * (i + c)) return 3;
    }
    typed_notify(record_negative, 17);
    if (count != 2 || events[0] != 17 || events[1] != -17) return 4;
    if (typed_unit(42) != 0 || count != 3 || events[2] != 42) return 5;
    return 0;
}
