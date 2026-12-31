#define TRY_SHARE
#include "replacement.h"

static int fail_share;

H try_share(H h) {
    if (h != SOURCE || !refs[h] || events) __builtin_trap();
    record(1);
    if (fail_share) return 0;
    ++refs[prepared];
    return prepared_handle();
}

#ifdef CHECK_FAILURES
int main(int argc, char **argv) {
    if (argc > 1) {
        int mode = argv[1][0] == '1', copy = argv[1][1] == '1', alias = argv[1][2] == '1';
        fail_share = argv[1][3] != 'b';
        H i = argv[1][3] == 's' ? 0 : alias ? INT64_MIN : 1;
        run(mode, copy, alias, i);
        return 1;
    }
    return successes();
}
#endif
