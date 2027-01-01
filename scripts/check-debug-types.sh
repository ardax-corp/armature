#!/usr/bin/env bash
# Check recursive types and inspect both alternatives of a tagged object.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/debug-types.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/debug_types.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64 x86_64-macos aarch64-macos)
fi
dwarf=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for arch in "${targets[@]}"; do
    "$work/emit" "$arch" >"$work/$arch.o"
    "$dwarf" --verify "$work/$arch.o"
    "$dwarf" --debug-info "$work/$arch.o" >"$work/$arch.meta"
    grep -q DW_TAG_pointer_type "$work/$arch.meta"
    grep -q DW_TAG_structure_type "$work/$arch.meta"
    [[ $(grep -c DW_TAG_member "$work/$arch.meta") == 5 ]]
    grep -q DW_TAG_variant_part "$work/$arch.meta"
    [[ $(grep -cw DW_TAG_variant "$work/$arch.meta") == 2 ]]
    [[ $(grep -c DW_AT_discr_value "$work/$arch.meta") == 2 ]]
done

# The host has no debug information. GDB must obtain the layout from Armature.
cc -O0 -g0 -x c - -x none "$work/x86_64.o" -o "$work/run" <<'C'
struct Node { long value; struct Node *next; };
struct Choice { unsigned tag; union { long debit; unsigned long credit; }; };
extern struct Node *identity(struct Node *, struct Choice *);
int main(void) {
    struct Node tail = {42, 0}, head = {-7, &tail};
    struct Choice choice = {.tag = 1, .debit = -11};
    if (identity(&head, &choice) != &head) return 1;
    choice.tag = 2;
    choice.credit = 31;
    return identity(&head, &choice) != &head;
}
C
cat >"$work/inspect.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
break identity
run
printf "node size %d, pointer size %d\n", (int)sizeof(*head), (int)sizeof(head)
printf "head %ld, tail %ld, end %d\n", head->value, head->next->value, head->next->next == 0
printf "snapshot %ld, tail %ld\n", snapshot.value, snapshot.next->value
printf "first choice "
output *choice
printf "\n"
continue
printf "second choice "
output *choice
printf "\n"
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/inspect.gdb" "$work/run" >"$work/log" 2>&1 &&
    grep -Fxq "node size 16, pointer size 8" "$work/log" &&
    grep -Fxq "head -7, tail 42, end 1" "$work/log" &&
    grep -Fxq "snapshot -7, tail 42" "$work/log" &&
    awk '/^first choice / && /debit = -11/ && !/credit/ { first = 1 }
         /^second choice / && /credit = 31/ && !/debit/ { second = 1 }
         END { exit !(first && second) }' "$work/log" &&
    grep -q "exited normally" "$work/log" ||
    { cat "$work/log" >&2; exit 1; }
echo "GDB followed recursive pointers from both an argument and a memory-backed local"
echo "GDB displayed only the active payload after the discriminant changed"
