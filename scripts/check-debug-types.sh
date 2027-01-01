#!/usr/bin/env bash
# Check recursive types, callback prototypes, unions, tagged objects and fixed arrays.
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
    [[ $(grep -cw DW_TAG_pointer_type "$work/$arch.meta") == 6 ]]
    [[ $(grep -cw DW_TAG_subroutine_type "$work/$arch.meta") == 2 ]]
    [[ $(grep -cw DW_TAG_formal_parameter "$work/$arch.meta") == 7 ]]
    [[ $(grep -cw DW_TAG_unspecified_parameters "$work/$arch.meta") == 1 ]]
    grep -q DW_TAG_structure_type "$work/$arch.meta"
    [[ $(grep -cw DW_TAG_union_type "$work/$arch.meta") == 1 ]]
    [[ $(grep -c DW_TAG_member "$work/$arch.meta") == 20 ]]
    [[ $(grep -cw DW_TAG_array_type "$work/$arch.meta") == 4 ]]
    [[ $(grep -cw DW_TAG_subrange_type "$work/$arch.meta") == 4 ]]
    [[ $(grep -Ec 'DW_AT_lower_bound[[:space:]]+\((0x)?0+\)' "$work/$arch.meta") == 4 ]]
    [[ $(grep -cw DW_TAG_enumeration_type "$work/$arch.meta") == 3 ]]
    [[ $(grep -cw DW_TAG_enumerator "$work/$arch.meta") == 6 ]]
    for type in i8 u8 i16 u16 Direction Status Reverse Forward Ready Unknown Operation Debit Credit Sample sample bits low Hooks score report; do
        grep -Eq "DW_AT_name[[:space:]]+\(\"$type\"\)" "$work/$arch.meta"
    done
    for count in 2 3; do
        grep -Eq "DW_AT_count[[:space:]]+\((0x)?0*${count}\)" "$work/$arch.meta"
    done
    [[ $(grep -c DW_AT_GNU_vector "$work/$arch.meta") == 0 ]]
    grep -q DW_TAG_variant_part "$work/$arch.meta"
    [[ $(grep -cw DW_TAG_variant "$work/$arch.meta") == 2 ]]
    [[ $(grep -c DW_AT_discr_value "$work/$arch.meta") == 2 ]]
done

# The host has no debug information. GDB must obtain the layout from Armature.
cc -O0 -g0 -x c - -x none "$work/x86_64.o" -o "$work/run" <<'C'
struct Node { long value; struct Node *next; };
struct Choice { unsigned tag; union { long debit; unsigned long credit; }; };
union Sample { float value; unsigned bits; unsigned short low; };
struct Grid {
    long id; int cells[2][3];
    signed char delta; unsigned char level;
    short bias; unsigned short limit; unsigned char flags[2];
    short directions[2]; union Sample sample; unsigned long status;
};
struct Hooks { long (*score)(struct Node *, double); void (*report)(unsigned, ...); };
static long score_node(struct Node *node, double factor) { return node->value * factor; }
static void report_code(unsigned code, ...) { (void)code; }
extern struct Node *identity(struct Node *, struct Choice *, struct Grid *, struct Hooks *);
int main(void) {
    struct Node tail = {42, 0}, head = {-7, &tail};
    struct Choice choice = {.tag = 1, .debit = -11};
    struct Grid grid = {73, {{5, 6, -7}, {-1000, 20, 30}},
                        -128, 255, -32768, 65535, {128, 254}, {-32768, 1}, {.value = 3.125f}, ~0UL};
    struct Hooks hooks = {score_node, report_code};
    if (identity(&head, &choice, &grid, &hooks) != &head) return 1;
    choice.tag = 2;
    choice.credit = 31;
    grid.sample.bits = 0x3f80002a;
    return identity(&head, &choice, &grid, &hooks) != &head;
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
printf "grid size %d, cells %d, row %d\n", (int)sizeof(*grid), (int)sizeof(grid->cells), (int)sizeof(grid->cells[0])
printf "grid %ld, cells %d %d %d\n", grid->id, grid->cells[0][2], grid->cells[1][0], grid->cells[1][2]
printf "narrow sizes %d %d %d %d %d\n", (int)sizeof(grid->delta), (int)sizeof(grid->level), (int)sizeof(grid->bias), (int)sizeof(grid->limit), (int)sizeof(grid->flags)
printf "narrow values %d %d %d %d flags %d %d\n", (int)grid->delta, (int)grid->level, (int)grid->bias, (int)grid->limit, (int)grid->flags[0], (int)grid->flags[1]
printf "enum sizes %d %d\n", (int)sizeof(grid->directions[0]), (int)sizeof(grid->status)
printf "enum names "
output grid->directions[0]
printf " "
output grid->directions[1]
printf " "
output grid->status
printf "\n"
printf "union sizes %d %d\n", (int)sizeof(grid->sample), (int)sizeof(grid->sample.low)
printf "union value %.3f, bits %x\n", grid->sample.value, grid->sample.bits
ptype hooks->score
ptype hooks->report
if sizeof(*hooks) != 16 || (unsigned long)hooks->score != (unsigned long)&score_node || (unsigned long)hooks->report != (unsigned long)&report_code
    quit 1
end
printf "first tag "
output choice->tag
printf "\n"
printf "first choice "
output *choice
printf "\n"
continue
printf "union bits %x, low %d\n", grid->sample.bits, (int)grid->sample.low
printf "second tag "
output choice->tag
printf "\n"
printf "second choice "
output *choice
printf "\n"
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/inspect.gdb" "$work/run" >"$work/log" 2>&1 &&
    grep -Fxq "node size 16, pointer size 8" "$work/log" &&
    grep -Fxq "head -7, tail 42, end 1" "$work/log" &&
    grep -Fxq "snapshot -7, tail 42" "$work/log" &&
    grep -Fxq "grid size 56, cells 24, row 12" "$work/log" &&
    grep -Fxq "grid 73, cells -7 -1000 30" "$work/log" &&
    grep -Fxq "narrow sizes 1 1 2 2 2" "$work/log" &&
    grep -Fxq "narrow values -128 255 -32768 65535 flags 128 254" "$work/log" &&
    grep -Fxq "enum sizes 2 8" "$work/log" &&
    grep -Fxq "enum names Reverse Forward Unknown" "$work/log" &&
    grep -Fxq "union sizes 4 2" "$work/log" &&
    grep -Fxq "union value 3.125, bits 40480000" "$work/log" &&
    grep -Fxq "union bits 3f80002a, low 42" "$work/log" &&
    grep -Fxq "type = i64 (*)(struct Node *, f64)" "$work/log" &&
    grep -Fxq "type = void (*)(u32, ...)" "$work/log" &&
    grep -Fxq "first tag Debit" "$work/log" &&
    grep -Fxq "second tag Credit" "$work/log" &&
    awk '/^first choice / && /debit = -11/ && !/credit/ { first = 1 }
         /^second choice / && /credit = 31/ && !/debit/ { second = 1 }
         END { exit !(first && second) }' "$work/log" &&
    grep -q "exited normally" "$work/log" ||
    { cat "$work/log" >&2; exit 1; }
echo "GDB followed recursive pointers from both an argument and a memory-backed local"
echo "GDB displayed only the active payload after the discriminant changed"
echo "GDB sized and indexed both rows of a fixed array inside a record"
echo "GDB distinguished signed and unsigned byte and halfword fields"
echo "GDB displayed signed and unsigned enumerators through array and record fields"
echo "GDB read float, integer and halfword views of the same union storage"
echo "GDB matched fixed and variadic callback signatures and addresses"
