#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p target
work=$(mktemp -d target/product-pairs.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" --engine wasm --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off testing/product_pairs.coil >"$work/pairs.o"
scripts/run-linux-fixture.sh x86_64 "$work/run" tests/product_pairs.c "$work/pairs.o"

# Check each symbol separately, including the 32-bit encodings where
# objdump can put a redundant REX prefix before the mnemonic.
objdump -d -Mintel "$work/pairs.o" | awk '
    /<pair_.*>:/ { name = $NF; counts[name] = 0; ++symbols }
    /[[:space:]]i?mul[[:space:]]/ { ++counts[name] }
    /\[rsp/ { stack[name] = 1 }
    END {
        for (symbol in counts) {
            if (counts[symbol] != 1) {
                print symbol, "expected one multiply, saw", counts[symbol]
                failed = 1
            }
            if (symbol !~ /^<pair_high_/ && !stack[symbol]) {
                print symbol, "expected stack pressure"
                failed = 1
            }
        }
        if (symbols != 17) { print "expected 17 product symbols, saw", symbols; exit 1 }
        exit failed
    }
'
echo "x86_64 full product pairs passed"
