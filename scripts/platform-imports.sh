#!/usr/bin/env bash
# Use the two drivers and fixtures built by scripts/test.sh.
set -euo pipefail
target/test-section "$1" weighted_pick,weighted_total,bump_base target/group.cnmir \
    --unwind-tables --optimize >"$2-group.o"
target/test-import "$1" series target/series.mir --unwind-tables >"$2-series.o"
target/test-section "$1" exchange64,move_range target/platform-memory.cnmir \
    --allow-memory --optimize --unwind-tables >"$2-memory.o"
target/test-section "$1" --atomic-runtime >"$2-atomics.o"
target/test-section "$1" compare_word,increment_word,publish_word target/atomic.cnmir \
    --host 278 armature_cas64 i64,i64,i64,i64 --host 279 armature_fetch_add64 i64,i64,i64 \
    --optimize --unwind-tables >"$2-atomic-calls.o"
target/test-section "$1" choice,reading,integers,doubles,values,chosen,read_or,distance,difference,combine_pair,reversed \
    target/pairs-opt.cnmir --unwind-tables --optimize >"$2-pairs.o"
