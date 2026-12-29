#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long named_choice(long);
extern long bump(long);
extern long decrease(long);
extern long pick_word(_Bool, long, long, long);
extern long pick_loop(long, long, long);

static long calls;
long invoke_choice(long handle, long word) {
    ++calls;
    if (handle == 11) return bump(word);
    if (handle == 22) return decrease(word);
    return -10000;
}

int check_choices(void) {
    for (long n = -2; n <= 16; ++n) {
        calls = 0;
        long selected = pick_word(n > 0, 11, 22, n);
        if (selected != (n > 0 ? n + 3 : n - 1) || calls != 1) return 1;
        long total = pick_loop(n, 11, 22);
        long expected = 0;
        for (long i = 0; i < n; i++) expected += i == 0 || i > 3 ? 3 : -1;
        if (total != expected || calls != 1 + (n > 0 ? n : 0)) return 2;
        calls = 0;
        long named = named_choice(n);
        if (named != selected || calls != 1) return 3;
#ifndef CROSS_ENTRY
        printf("%ld\n%ld\n%ld\n", selected, total, named);
#endif
    }
    return pick_word(1, 22, 11, 9) != 8 || pick_word(0, 22, 11, 9) != 12;
}

#ifdef CHOICES_MAIN
int main(void) {
    return check_choices();
}
#endif
