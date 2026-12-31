#define TEXT_ROWS
#define TRY_KEEP
#include "replacement.h"

static int fail_keep;

H try_keep(H h) {
    if (h != SOURCE || events != 2 || refs[h] != 2 + (slot == SOURCE)) __builtin_trap();
    record(3);
    // The caller still owns the retained input on failure. Successful
    // compaction transfers that owner to the same or a different token.
    if (fail_keep) return 0;
    drop(h);
    ++refs[prepared];
    return prepared_handle();
}

#ifdef CHECK_FAILURES
int main(int argc, char **argv) {
    if (argc == 1) return successes();
    const char *arg = argv[1];
    int copy = arg[0] == '1', alias = arg[1] == '1';
    fail_keep = arg[2] != 'b';
    H index = arg[2] == 'k' ? 0 : alias ? INT64_MIN : 1;
    run(0, copy, alias, index);
    return 1;
}
#endif
