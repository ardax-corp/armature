#!/usr/bin/env bash
# Check typed stack environments and their generated scalar dispatchers.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-captures.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
selector=target/archive-build/debug/armature-select
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
cross=${1:-}

check_debug() {
    LC_ALL=C python3 - "$@" <<'PYTHON'
import re
import subprocess
import sys
from collections import Counter

arch, obj, group = sys.argv[1:]
def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)

if group == "captures":
    source, dispatcher = "captures.coil", "invoke_capture"
    expected = [("apply_twice", 11), (dispatcher, 5), (dispatcher, 6)]
elif group == "iteration":
    source, dispatcher = "iteration.coil", "invoke_i"
    expected = [("visit", 14), (dispatcher, 5)]
else:
    source, dispatcher = "two_captures.coil", "invoke_two"
    expected = [("apply", 10), ("apply", 11), (dispatcher, 5)]
lines = {int(r[2], 0): int(r[1]) for r in map(str.split, readelf("-wL").splitlines())
         if len(r) >= 3 and r[0].endswith(source) and r[1].isdigit()}
calls = [(r[4], int(r[0], 16) - (arch == "x86_64"))
         for r in map(str.split, readelf("-Wr").splitlines())
         if len(r) >= 5 and r[2] in {"R_X86_64_PLT32", "R_AARCH64_CALL26", "R_RISCV_CALL", "R_RISCV_CALL_PLT"}]
user = [(name, lines.get(pc)) for name, pc in calls if "::<lambda@" not in name]
assert Counter(user) == Counter(expected), (arch, user, lines)
symbols = {r[7]: (int(r[1], 16), int(r[2])) for r in map(str.split, readelf("-Ws").splitlines())
           if len(r) == 8 and r[3] == "FUNC" and r[6] != "UND"}
lambdas = [name for name in symbols if "::<lambda@" in name]
assert len(lambdas) == (2 if group == "two" else 1) and dispatcher in symbols, symbols
assert sorted(name for name, pc in calls if name in lambdas) == sorted(lambdas), calls
# The synthesized dispatcher has no source body of its own. Each call
# must point to the entry line of the specific lambda it selected.
for name, pc in calls:
    if name in lambdas:
        assert lines[pc] == lines[symbols[name][0]], (arch, name, pc, lines)
frames = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
ranges = sorted((int(lo, 16), int(hi, 16)) for lo, hi in frames)
assert ranges == sorted((pc, pc + n) for pc, n in symbols.values()), (arch, ranges, symbols)
PYTHON
}

reject() {
    local reason=$1
    shift
    if "$host" "$archive" "$root" x86_64 "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid capture request: $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}

check() {
    local group=$1 root=$2 receiver=$3 symbol=$4 binding=$5 fixture=$6
    local archive="$work/$group.ccoil" arch flags
    local frontend=(--root "$stdlib" --auto-par off --fold-calls off "adapters/fixtures/$fixture.coil")
    "$coil" compile "${frontend[@]}" -o "$archive"
    "$selector" "$archive" --list >"$work/entries"
    local dispatch=("$symbol" i64,i64,i64)
    local callback=(--callback "$receiver" 0 "${dispatch[@]}")
    local infer=("$binding" "$root" "${dispatch[@]}")
    # In these fixtures the lexical order of lambda offsets is the MIR
    # construction order, which also determines tags for a shared dispatcher.
    local labels=() names=() label name
    while read -r label name; do
        labels+=(--capture "$label" "${dispatch[@]}")
        names+=(--capture "@$name" "${dispatch[@]}")
    done < <(awk -v prefix="${root}::<lambda@" 'index($2, prefix) == 1' "$work/entries" | sort -t@ -k2n)
    if [[ $group != two ]]; then
        [[ ${#labels[@]} == 4 ]]
    else
        [[ ${#labels[@]} == 8 ]]
    fi

    for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
        for flags in 0 3; do
            local options=("$root" "$arch" --typed --allow-memory "${callback[@]}")
            if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
            "$host" "$archive" "${options[@]}" "${labels[@]}" >"$work/out.o"
            "$host" "$archive" "${options[@]}" "${names[@]}" >"$work/names.o"
            "$host" "$archive" "${options[@]}" "${infer[@]}" >"$work/inferred.o"
            "$host" --source --root "$stdlib" "adapters/fixtures/$fixture.coil" \
                "${options[@]}" "${infer[@]}" >"$work/source.o"
            for variant in names inferred source; do cmp "$work/out.o" "$work/$variant.o"; done
            if [[ $arch == *-* ]]; then
                if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_${group}-$flags.o"
                fi
                continue
            fi
            test -z "$(nm -u "$work/out.o")"
            if [[ $flags == 3 ]]; then check_debug "$arch" "$work/out.o" "$group"; fi
            if [[ $arch == x86_64 || $cross == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "tests/typed_direct_$group.c" "$work/out.o"
            fi
            if [[ $arch == x86_64 && $group == two ]]; then
                # A guard page immediately follows an invalid tag.
                cc -O2 -Wall -Wextra -Werror -DCHECK_TAG tests/two_captures.c "$work/out.o" -o "$work/tag"
                "$work/tag"
            fi
            if [[ $arch == x86_64 && $flags == 3 ]]; then
                cc -O2 -Wall -Wextra -Werror "-D${group^^}_MAIN" "tests/$fixture.c" "$work/out.o" -o "$work/reference"
                "$work/reference" >"$work/direct.txt"
                for engine in native wasm; do
                    "$coil" --engine "$engine" "${frontend[@]}" >"$work/$engine.txt"
                    cmp "$work/direct.txt" "$work/$engine.txt"
                done
            fi
        done
        echo "$arch direct typed $group passed"
    done

    reject 'requires --typed' "${infer[@]}"
    reject 'requires --allow-memory' --typed "${callback[@]}" "${infer[@]}"
    local opts=(--typed --allow-memory "${callback[@]}")
    reject 'duplicate function target' "${opts[@]}" "${labels[@]}" "${names[@]}"
    reject 'no captured targets' "${opts[@]}" "$binding" "$receiver" "${dispatch[@]}"
    reject 'cannot mix function handles and captures' "${opts[@]}" "${infer[@]}" --function "@$root" 1 "${dispatch[@]}"
    reject 'unknown capture target' "${opts[@]}" --capture @missing "${dispatch[@]}"
    reject 'leading i64' "${opts[@]}" "$binding" "$root" "$symbol" i64,f64,i64
    reject 'capture signature mismatch' "${opts[@]}" "$binding" "$root" wrong bool,i64,i64
    reject 'conflicting callback dispatchers' "${opts[@]}" "$binding" "$root" wrong i64,i64,i64
    reject 'unbound callback parameter' --typed --allow-memory "${infer[@]}"
    if [[ $group == two ]]; then
        reject 'expected one captured target' "${opts[@]}" --capture-in two "${dispatch[@]}"
        reject 'unbound function target' "${opts[@]}" "${labels[@]:0:4}"
    fi
}

check captures captured apply_twice invoke_capture --capture-in captures
check two two apply invoke_two --capture-all-in two_captures
check iteration repeated visit invoke_i --capture-in iteration

# A previously constructed closure is still needed after the next one is
# created. Reusing the same slot here would change the program's result.
archive="$work/carried.ccoil"
"$coil" compile --root "$stdlib" --auto-par off --fold-calls off adapters/fixtures/carried.coil -o "$archive"
for f in carried lag; do
    root="run_$f"
    reject 'must be used locally' --typed --allow-memory \
        --callback consume 0 invoke_old i64,i64,i64 \
        --capture-in "$f" invoke_old i64,i64,i64 --capture-in "$root" invoke_old i64,i64,i64
done

# At the 256-argument limit there is no spare slot to carry a tag.
# Also combine an imported callback and a reporter with a generated
# dispatcher so a misplaced definition changes the called symbol.
python3 - >"$work/wide.coil" <<'PYTHON'
args = ", ".join(f"int x{i}" for i in range(255))
values = ", ".join(str(i) for i in range(255))
print(f"""use io::sync::println;
#[inline(never)]
fn many(fn({args}) -> int f) -> int {{
    return f({values});
}}
#[inline(never)]
fn wide(int n, fn(int x) -> int finish) -> int {{
    let a = many(fn ({args}) use (n) => x0 + x254 + n);
    let b = many(fn ({args}) use (n) => x1 + x253 * n);
    return finish(a + b);
}}
fn main() {{ println(wide(4, fn (int x) => x).show())?; }}""")
PYTHON
signature=i64,i64$(printf ',i64%.0s' {1..255})
"$host" --source --root "$stdlib" "$work/wide.coil" wide x86_64 report \
    --typed --allow-memory --optimize --callback wide 1 finish_word i64,i64,i64 \
    --callback many 0 invoke_many "$signature" --capture-all-in wide invoke_many "$signature" >"$work/wide.o"
cc -std=c11 -O2 -Wall -Wextra -Werror "$work/wide.o" -xc - -o "$work/wide" <<'C'
extern long wide(long, long);
long report(long reason, long site) { return reason + site; }
long finish_word(long token, long x) { return token + x; }
int main(void) {
    return wide(4, 3) != 1274 || wide(-1, -7) != -6;
}
C
"$work/wide"
echo "full-width shared dispatcher passed"

# Force a real stack walk from the reporter through the generated dispatcher.
"$host" "$work/captures.ccoil" captured x86_64 report --typed --allow-memory \
    --optimize --debug-lines --unwind-tables \
    --capture-in captured invoke_capture i64,i64,i64 \
    --callback apply_twice 0 invoke_capture i64,i64,i64 >"$work/stack.o"
cc -std=c11 -O2 -Wall -Wextra -Werror -fomit-frame-pointer \
    tests/direct_capture_unwind.c "$work/stack.o" -o "$work/stack"
"$work/stack"

# A larger group uses a switch. Every lambda must read its own snapshot.
python3 - >"$work/seven.coil" <<'PYTHON'
print("""use io::sync::println;
#[inline(never)]
fn call_it(fn(int x) -> int f, int x) -> int { return f(x); }
#[inline(never)]
fn seven(int n) -> int {""")
for i in range(7):
    print(f"    let v{i} = call_it(fn (int x) use (n) => x * {i + 1} + n, {i});")
print("    return " + " + ".join(f"v{i}" for i in range(7)) + ";")
print("}\nfn main() { println(seven(3).show())?; }")
PYTHON
"$host" --source --root "$stdlib" "$work/seven.coil" seven x86_64 \
    --typed --allow-memory --optimize --debug-lines \
    --callback call_it 0 dispatch_seven i64,i64,i64 \
    --capture-all-in seven dispatch_seven i64,i64,i64 >"$work/seven.o"
cc -std=c11 -O2 -Wall -Wextra -Werror "$work/seven.o" -xc - -o "$work/seven" <<'C'
extern long seven(long);
int main(void) { return seven(3) != 133 || seven(-2) != 98; }
C
"$work/seven"
echo "seven-target shared dispatcher passed"
