#!/usr/bin/env bash
# Integration checks for the optional archive driver. Run build-archive.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
work=$(mktemp -d target/archive-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
driver=scripts/archive-object.sh
input=$work/input.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/group.coil -o "$input"
"$driver" "$input" --list > "$work/entries"
label() {
    awk -F '\t' -v name="$1" '$2 == name { print $1; seen++ } END { if (seen != 1) exit 1 }' "$work/entries"
}
base=$(label bump_base)
pick=$(label weighted_pick)
for arch in x86_64 aarch64 riscv64; do
    "$driver" "$input" weighted_pick,weighted_total,bump_base "$arch" "$work/group.o"
    "$driver" "$input" weighted_total "$arch" "$work/caller.o" \
        --import "$base" bump_base i64 --import "$pick" weighted_pick f64,bool,f64,i64
    "$driver" "$input" bump_base,weighted_pick "$arch" "$work/provider.o"
    readelf -rW "$work/caller.o" > "$work/relocs"
    grep -q ' weighted_pick ' "$work/relocs"
    grep -q ' bump_base ' "$work/relocs"
    if [[ $arch == "$(uname -m)" ]]; then
        cat > "$work/check.c" <<'C'
extern double weighted_total(long, double);
int main(void) {
    return weighted_total(2, 1.5) != 20.5 || weighted_total(-2, 3.5) != 3.5;
}
C
        cc "$work/check.c" "$work/group.o" -o "$work/group"
        "$work/group"
        cc "$work/check.c" "$work/caller.o" "$work/provider.o" -o "$work/split"
        "$work/split"
    fi
done
# Failure paths must not publish partial output.
cp "$work/group.o" "$work/existing.o"
reject() {
    if "$driver" "$1" "$2" x86_64 "$work/existing.o" 2> "$work/error"; then
        echo "unexpected success for $2" >&2
        exit 1
    fi
    grep -q "$3" "$work/error" || { cat "$work/error" >&2; exit 1; }
    cmp "$work/group.o" "$work/existing.o"
}
reject "$input" weighted 'missing function'
reject "$input" bump_base,bump_base 'repeated function'
reject "$input" weighted_total 'unbound MIR call target'
head -c 64 "$input" > "$work/broken.ccoil"
reject "$work/broken.ccoil" weighted_total 'cannot read Coil archive'
echo "Archive selection, linked execution, and failure handling passed"
