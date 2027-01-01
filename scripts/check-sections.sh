#!/usr/bin/env bash
# Compare against the objects and trap handler produced by check-adapter.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
mkdir -p target
coil package --release --fold-calls off --allow-read --root src --root adapters --root "$stdlib" \
    adapters/native.coil -o target/test-section
for fixture in integer floating boolean select recursion group pairs numeric clock_calls callbacks choices captures two_captures iteration carried factory retained samples temporary small writes nested products construct forward child lanes text_rows elements reduce extrema mapped dot mixed_dot mixed_stores rounded counts masks lane_ops store_loops store_ranges; do
    coil compile --auto-par off --fold-calls off --root "$stdlib" \
        "adapters/fixtures/$fixture.coil" -o "target/$fixture.ccoil"
done
coil compile --allow-memory --auto-par off --fold-calls off --root "$stdlib" \
    adapters/fixtures/raw.coil -o target/raw.ccoil
coil compile --auto-par off --fold-calls off --root "$stdlib" testing/owned_write.coil -o target/owned_write.ccoil
coil compile --auto-par off --fold-calls off --root "$stdlib" testing/owned_bounds.coil -o target/owned_bounds.ccoil
coil compile --auto-par off --fold-calls off --root "$stdlib" testing/owned_arithmetic.coil -o target/owned_arithmetic.ccoil
coil compile --auto-par off --fold-calls off --root "$stdlib" testing/owned_power.coil -o target/owned_power.ccoil
coil compile --auto-par off --fold-calls off --early-free off --root "$stdlib" \
    adapters/fixtures/temporary.coil -o target/temporary-late.ccoil
coil compile --allow-memory --auto-par off --fold-calls off --root "$stdlib" \
    adapters/fixtures/atomic.coil -o target/atomic.ccoil
python3 -B testing/sections.py
for engine in native wasm; do
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/group.coil > "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/callbacks.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/choices.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/captures.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/two_captures.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/iteration.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/carried.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/factory.coil >> "target/group-$engine.txt"
    coil --engine "$engine" --auto-par off --fold-calls off --root "$stdlib" \
        adapters/fixtures/retained.coil >> "target/group-$engine.txt"
done
host=$(uname -m)
for mode in niche niche-opt forward forward-opt tag_fields tag_fields-opt child child-opt owned_child owned_child-opt owned_forward owned_forward-opt mapped mapped-opt dot dot-opt mixed_dot mixed_dot-opt mixed_stores mixed_stores-opt rounded rounded-opt counts counts-opt masks masks-opt lane_ops lane_ops-opt store_loops store_loops-opt store_ranges store_ranges-opt; do
    cc -std=c11 -O2 -Wall -Wextra -Werror "tests/${mode%-opt}.c" "target/$host-$mode.o" -o "target/check-$mode"
    "target/check-$mode"
    if [[ $mode == store_ranges* ]]; then
        cc -std=c11 -O2 -Wall -Wextra -Werror tests/independent_stores.c \
            "target/$host-$mode.o" -o "target/check-independent-$mode"
        "target/check-independent-$mode"
    fi
done
for mode in pairs pairs-opt split; do
    objects=("target/$host-$mode.o")
    if [[ $mode == split ]]; then
        objects=("target/$host-pairs-consumers.o" "target/$host-pairs-providers.o")
    fi
    cc -std=c11 -O2 -Wall -Wextra -Werror tests/pairs.c "${objects[@]}" -o target/check-pairs
    target/check-pairs
done
for fixture in reduce reduce-opt extrema extrema-opt; do
    cc -std=c11 -O2 -Wall -Wextra -Werror "tests/${fixture%-opt}.c" "target/$host-$fixture.o" -o target/check-reduce
    target/check-reduce
done
cc -std=c11 -O2 -Wall -Wextra -Werror tests/index.c "target/$host-index.o" -o target/check-index
target/check-index
cc -std=c11 -O2 -Wall -Wextra -Werror -DUNWIND tests/index.c "target/$host-unwind.o" "target/$host-elements.o" -o target/check-unwind
target/check-unwind
cc -std=c11 -O2 -Wall -Wextra -Werror tests/owned_read.c "target/$host-owned-read.o" "target/$host-owned-write.o" "target/$host-owned-arithmetic.o" "target/$host-owned-power.o" -o target/check-owned-read
target/check-owned-read
cc -std=c11 -O2 -Wall -Wextra -Werror tests/temporary.c "target/$host-temporary.o" -o target/check-temporary
target/check-temporary
cc -std=c11 -O2 -Wall -Wextra -Werror -DSMALL tests/temporary.c "target/$host-small.o" -o target/check-small
target/check-small
cc -std=c11 -O2 -Wall -Wextra -Werror tests/writes.c "target/$host-writes.o" -o target/check-writes
target/check-writes
cc -std=c11 -O2 -Wall -Wextra -Werror tests/nested.c "target/$host-nested.o" -o target/check-nested
target/check-nested
cc -std=c11 -O2 -Wall -Wextra -Werror -DTEXT_ROWS tests/nested.c "target/$host-text_rows.o" -o target/check-text
target/check-text
cc -std=gnu11 -O2 -Wall -Wextra -Werror -DCHECK_TAG tests/two_captures.c "target/$host-two.o" -o target/check-tag
target/check-tag
for mode in group split; do
    objects=("target/$host-group.o" "target/$host-dispatch.o" "target/$host-factory.o" "target/$host-retained.o")
    if [[ $mode == split ]]; then
        objects=("target/$host-caller.o" "target/$host-provider.o"
                 "target/$host-dispatch-consumer.o" "target/$host-dispatch-provider.o"
                 "target/$host-factory-consumer.o" "target/$host-factory-provider.o"
                 -DCOIL_RC "target/$host-runtime.o" "target/$host-owned.o" "target/$host-samples.o")
    fi
    cc -std=c11 -O2 -Wall -Wextra -Werror tests/section_calls.c tests/dispatch.c tests/choices.c tests/captures.c tests/two_captures.c \
        tests/factory.c tests/retained.c \
        tests/iteration.c tests/carried.c "target/$host-carried.o" "target/$host-iteration.o" "target/$host-two.o" "target/$host-captures.o" \
        "target/$host-branch_sum.o" "${objects[@]}" "target/$host-choices-$mode.o" "target/$host-numeric.o" "target/$host-clocks.o" "target/$host-raw.o" -o target/check-sections
    target/check-sections > "target/group-$mode.txt"
    for engine in native wasm; do
        diff -u "target/group-$engine.txt" "target/group-$mode.txt"
    done
done
echo "Single and split modules match Coil native and wasm"
