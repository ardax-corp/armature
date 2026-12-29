#!/usr/bin/env bash
# Compare against the objects and trap handler produced by check-adapter.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
mkdir -p target
coil package --release --fold-calls off --allow-read --root src --root adapters --root "$stdlib" \
    adapters/native.coil -o target/test-section
for fixture in integer floating boolean select recursion; do
    coil compile --auto-par off --fold-calls off --root "$stdlib" \
        "adapters/fixtures/$fixture.coil" -o "target/$fixture.ccoil"
done
python3 -B testing/sections.py
cc -std=c11 -O2 -Wall -Wextra -Werror -x c - -x none "target/$(uname -m)-branch_sum.o" \
    -o target/check-recursion <<'C'
#include <stdint.h>
extern int64_t branch_sum(int64_t);
int main(void) {
    return branch_sum(0) != 0 || branch_sum(1) != 1 || branch_sum(10) != 55;
}
C
target/check-recursion
