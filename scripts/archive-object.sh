#!/usr/bin/env bash
# Read trusted compiler output. Never execute the input archive.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
selector=$root/target/archive-build/debug/armature-select
emitter=${ARMATURE_EMITTER:-$root/target/armature-emit}
if [[ ! -x $selector || ! -x $emitter ]]; then
    echo "Run scripts/build-archive.sh first" >&2
    exit 1
fi
if [[ $# == 2 && $2 == --list ]]; then
    exec "$selector" "$1" --list
fi
selection=--select
if [[ ${2:-} == --closure ]]; then
    selection=--closure
    set -- "$1" "${@:3}"
fi
if [[ $# -lt 4 || $2 == --list || $4 != *.o || -d $4 || $1 -ef $4 ]]; then
    echo "usage: $0 ARCHIVE.ccoil [--closure] NAMES ARCH OUTPUT.o [HANDLER] [OPTIONS...] or ARCHIVE.ccoil --list" >&2
    exit 2
fi
archive=$1
names=$2
arch=$3
output=$4
shift 4
# Stage next to the destination to publish with a single rename.
tmp=$(mktemp -d -- "$(dirname -- "$output")/.armature.XXXXXXXX")
trap 'rm -f -- "$tmp/bodies.cnmir" "$tmp/options.cnmir" "$tmp/module.o" "$tmp/lines" "$tmp/statics"; rmdir -- "$tmp"' EXIT
# Resolve symbolic labels in the same archive decode as dependency selection.
# Only positional label arguments are replaced. Keep shell arguments intact.
options=("$@")
requests=()
positions=()
source_map=()
snapshot=()
externs=()
proof=()
for ((i=0; i < $#; i++)); do
    case ${options[i]} in
        --snapshot-statics|--startup)
            if (( ${#snapshot[@]} || i + 1 >= $# )); then
                echo "expected --snapshot-statics PREFIX or --startup PREFIX once" >&2
                exit 2
            fi
            snapshot=(--snapshot-map "$tmp/statics" "${options[i+1]}")
            if [[ ${options[i]} == --startup ]]; then snapshot[0]=--startup-map; fi
            options[i]=--snapshot-map
            options[i+1]="$tmp/statics"
            ((i+=1)) ;;
        --debug-lines)
            if (( ${#source_map[@]} )); then echo "repeated --debug-lines" >&2; exit 2; fi
            source_map=(--line-map "$tmp/lines")
            map_at=$i ;;
        --import|--capture|--function|--factory|--capture-in|--capture-all-in)
            kind=${options[i]#--}
            value=${options[i+1]:-}
            if [[ $kind == factory ]]; then
                value=@$value
            elif [[ $kind == capture-in || $kind == capture-all-in ]]; then
                options[i]=--capture
                value=@$value
            fi
            if [[ $value == @* || ( $kind == import && $selection == --closure ) ]]; then
                positions+=("$((i+1))")
                requests+=("$kind:$value")
            fi
            if [[ $kind == function ]]; then ((i+=4)); else ((i+=3)); fi ;;
        --option-bodies)
            echo "Use --import-option NAME or --import-mixed NAME to select option providers" >&2
            exit 2 ;;
        --import-region|--import-borrowed|--import-option|--import-mixed)
            kind=${options[i]#--import-}
            if [[ $kind == option || $kind == mixed ]]; then
                kind=option
                proof=(--option-bodies "$tmp/options.cnmir")
            fi
            positions+=("$((i+1))")
            requests+=("$kind:@${options[i+1]:-}")
            ((i+=1)) ;;
        --import-factory)
            positions+=("$((i+1))")
            requests+=("import:${options[i+1]:-}")
            ((i+=6)) ;;
        --forward-factory)
            for offset in 1 2; do
                positions+=("$((i+offset))")
                requests+=("forward:@${options[i+offset]:-}")
            done
            ((i+=2)) ;;
        --cache-dir)
            emitter=$root/target/armature-emit-cached
            if [[ ! -x $emitter ]]; then
                echo "Run scripts/build-archive.sh --cache for --cache-dir" >&2
                exit 1
            fi
            ((i+=1)) ;;
        --jobs|--retain-return|--coil-unwind|--defer|--mixed-pairs|--export-mixed) ((i+=1)) ;;
        --coil-static) ((i+=2)) ;;
        --extern)
            externs+=(--bound-extern "${options[i+1]:-}")
            ((i+=3)) ;;
        --host|--static) ((i+=3)) ;;
        --callback) ((i+=4)) ;;
    esac
done
if [[ ${snapshot[0]:-} != --startup-map ]]; then externs=(); fi
reply=$("$selector" "${source_map[@]}" "${externs[@]}" "${snapshot[@]}" "${proof[@]}" "$archive" "$selection" "$names" "$tmp/bodies.cnmir" "${requests[@]}")
mapfile -t lines <<< "$reply"
if (( ${#lines[@]} != 1 + ${#positions[@]} )); then
    echo "Unexpected archive selector output. Rebuild with scripts/build-archive.sh" >&2
    exit 1
fi
for i in "${!positions[@]}"; do
    options[${positions[i]}]=${lines[i+1]}
done
if (( ${#source_map[@]} )); then
    options=("${options[@]:0:map_at}" "${source_map[@]}" "${options[@]:map_at+1}")
fi
"$emitter" "$arch" "${lines[0]}" "$tmp/bodies.cnmir" "${options[@]}" "${proof[@]}" > "$tmp/module.o"
mv -T -- "$tmp/module.o" "$output"
