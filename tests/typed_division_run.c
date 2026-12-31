// Report directly to the parent process, even on freestanding Linux.
typedef unsigned long long Word;
typedef void (*Reporter)(Word *, Word, Word);
extern Word checked_divide(Word, Word, Reporter, Word *, Word);
extern void write_report(const Word *);

static void report(Word *context, Word reason, Word site) {
    Word record[] = {++*context, reason, site};
    write_report(record);
}

int main(void) {
    Word context = 0xabcdef0123456789ULL;
    Word site = 0xfedcba9876543210ULL;
    if (checked_divide(~0ULL, 3, report, &context, site) != ~0ULL / 3) return 1;
    if (context != 0xabcdef0123456789ULL) return 2;
    (void)checked_divide(9, 0, report, &context, site);
    return 3;
}
