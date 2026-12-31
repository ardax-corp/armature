typedef long long H;
#define INT64_MAX 9223372036854775807LL
#define INT64_MIN (-INT64_MAX - 1)
#define ROWS INT64_MIN
#define ROW INT64_MAX
#define COPY (INT64_MIN + 17)
extern H guard_numeric(H, H, H, H);
extern H guard_floating(H, double, double);
extern H guard_mixed(H, H, H, double);
extern H guard_joined(H, H, H, double);
extern void write_report(const H *);

static H shared, events;

// Each state encodes the complete hook order. Even an aliasing share
// creates two obligations, released separately before and after the helper.
H test_length(H h) {
    if (events == 0 && h == ROWS) {
        events = 1;
        return 1;
    }
    if (events != 12345 || h != shared) __builtin_trap();
    events = 123456;
    return INT64_MAX;
}

H test_borrow(H h, H index) {
    if (events != 1 || h != ROWS || index) __builtin_trap();
    events = 12;
    return ROW;
}

H test_retain(H h) {
    if (events != 12 || h != ROW) __builtin_trap();
    events = 123;
    return h;
}

H test_share(H h) {
    if (events != 123 || h != ROW) __builtin_trap();
    events = 1234;
    return shared;
}

H test_read(H h, H index) {
    if (events != 123456 || h != shared || index < 0 || index == INT64_MAX) __builtin_trap();
    events = 1234567;
    return index;
}

void test_release(H h) {
    if (events == 1234 && h == ROW) {
        events = 12345;
    } else if ((events == 12345 || events == 123456 || events == 1234567) && h == shared) {
        events = events * 10 + 8;
    } else {
        __builtin_trap();
    }
}

H report(H reason, H site) {
    if (events != 123458 && events != 1234568) __builtin_trap();
    H record[] = { events, reason, site };
    write_report(record);
    return 0;
}

static int success(H a, H b, H bias, H expected) {
    events = 0;
    return guard_numeric(ROWS, a, b, bias) == expected && events == 12345678;
}

static int floating(double x, double scale, H expected) {
    events = 0;
    return guard_floating(ROWS, x, scale) == expected && events == 12345678;
}

static int mixed(H a, H b, double scale, H expected) {
    events = 0;
    return guard_mixed(ROWS, a, b, scale) == expected && events == 12345678;
}

static int joined(H a, H b, double x, H expected) {
    events = 0;
    return guard_joined(ROWS, a, b, x) == expected && events == 12345678;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        shared = argv[1][1] == '1' ? COPY : ROW;
        switch (argv[1][0]) {
        // The product fits. Add to the wrapped sum using checked arithmetic.
        case 'a': guard_numeric(ROWS, INT64_MAX, 1, INT64_MIN); break;
        case 'b': guard_numeric(ROWS, INT64_MAX, 0, 1); break;
        // The product overflows. Negation and subtraction wrap before the checked add.
        case 'c': guard_numeric(ROWS, INT64_MIN, 2, INT64_MIN); break;
        case 'd': guard_numeric(ROWS, INT64_MIN, 3, 3); break;
        // Valid arithmetic reaching the lower and upper bounds, respectively.
        case 'e': guard_numeric(ROWS, INT64_MAX, 1, 0); break;
        case 'f': guard_numeric(ROWS, INT64_MAX, 2, INT64_MAX); break;
        // The negative branch truncates -1.5 to -1. Positive overflow and
        // infinity saturate to the exclusive upper bound of the row.
        case 'g': guard_floating(ROWS, 2., -3.); break;
        case 'h': guard_floating(ROWS, 0x1p62, 2.); break;
        case 'i': guard_floating(ROWS, __builtin_inf(), 1.); break;
        // The integer addition must fail even if scaling would yield index zero.
        case 'j': guard_mixed(ROWS, INT64_MAX, 1, 0.); break;
        case 'k': guard_mixed(ROWS, INT64_MIN, -1, __builtin_nan("")); break;
        // Valid sums can still fail the bounds check after conversion.
        case 'l': guard_mixed(ROWS, -2, 3, -1.); break;
        case 'm': guard_mixed(ROWS, INT64_MAX, 0, 1.); break;
        // Both floating arms reach the checked sum, even when the final
        // conversion of a NaN product would have produced index zero.
        case 'n': guard_joined(ROWS, INT64_MAX, 1, -0.5); break;
        case 'o': guard_joined(ROWS, INT64_MIN, -1, 0.5); break;
        case 'p': guard_joined(ROWS, INT64_MAX, 1, __builtin_nan("")); break;
        // Valid sums reach the caller's bounds check on either arm.
        case 'q': guard_joined(ROWS, -3, 1, -0.5); break;
        case 'r': guard_joined(ROWS, 1, 1, 0x1p62); break;
        }
        return 1;
    }
    for (int copy = 0; copy < 2; ++copy) {
        shared = copy ? COPY : ROW;
        if (!success(3, 4, -13, 2)) return 2;
        if (!success(INT64_MIN, 1, 2, 2)) return 3;
        if (!success(INT64_MAX, 1, 3, 1)) return 4;
        if (!success(INT64_MAX, 2, 4, 4)) return 5;
        if (!success(INT64_MIN, 2, 5, 3)) return 6;
        if (!success(INT64_MIN, -1, INT64_MAX, 0)) return 7;
        if (!success(INT64_MIN, 3, 0, INT64_MAX - 2)) return 8;
        if (!floating(2.5, 1.5, 3)) return 9;
        if (!floating(-2., 3., 4)) return 10;
        if (!floating(2., -2., 0)) return 11;
        // Both comparisons must be false. Taking the negative branch yields 5.
        if (!floating(-0., 4., 0)) return 12;
        if (!floating(__builtin_nan(""), 4., 0)) return 13;
        if (!floating(0x1.fffffffffffffp62, 1., INT64_MAX - 1023)) return 14;
        if (!mixed(5, 2, 0.5, 3)) return 15;
        if (!mixed(INT64_MIN, 0, -0x1p-63, 1)) return 16;
        if (!mixed(INT64_MAX, 0, 0x1p-62, 2)) return 17;
        // Adding before the conversion preserves the one-unit difference.
        if (!mixed(INT64_MIN, INT64_MAX, -3.5, 3)) return 18;
        if (!mixed(INT64_MAX, -1, __builtin_nan(""), 0)) return 19;
        // The float phi selects -x or x + 1. The independent addition
        // must run before conversion, retaining the full integer precision.
        if (!joined(5, 2, -0.5, 3)) return 20;
        if (!joined(5, 2, 0.5, 10)) return 21;
        if (!joined(5, 2, -0., 7)) return 22;
        if (!joined(5, 2, __builtin_nan(""), 0)) return 23;
        if (!joined(INT64_MAX, INT64_MIN + 2, -2., 2)) return 24;
    }
    return 0;
}
