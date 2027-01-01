#!/usr/bin/env bash
# Build the two example clients outside the checkout, from nothing but the
# files that a user of Armature receives. Run after build-library.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
repo=$PWD
export PATH="$repo/.tools:$PATH"
coil=${COIL:-coil}
stdlib=$(realpath "${COIL_STDLIB:-../coil-stdlib/src}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work"/{include,lib,src,runtime,app,host,native}
# What is installed: the library and its headers, or the Coil sources.
cp target/armature.h interface/typed.h "$work/include/"
cp target/libarmature.so "$work/lib/"
cp -R src/. "$work/src/"
cp runtime/linux_jit.[ch] runtime/linux_frames.[ch] "$work/runtime/"
# What the user writes.
cp examples/client/* "$work/app/"
cd "$work"

cflags=(-std=c11 -O2 -Wall -Wextra -Werror)
cc "${cflags[@]}" -Iinclude -Iruntime app/host.c runtime/linux_jit.c \
    -Llib -larmature -Wl,-rpath,"$work/lib" -o host/client
for source in runtime/linux_jit runtime/linux_frames app/native_host; do
    cc "${cflags[@]}" -fPIC -c "$source.c" -o "native/$(basename "$source").o"
done
ar rcs native/libarmature_jit.a native/linux_jit.o native/linux_frames.o
ar rcs native/libclient_host.a native/native_host.o
"$coil" package --root src --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload client_host \
    --link-static "armature_jit=native/libarmature_jit.a" \
    --link-static "client_host=native/libclient_host.a" \
    app/native.coil -o native/client

host/client --run
native/client --run
echo "Both clients ran generated code in their own process"
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for target in "${targets[@]}"; do
    for client in host native; do
        dir="$work/$client/$target"
        mkdir "$dir"
        if [[ $client == host ]]; then
            host/client "$target" "$dir"
        else
            for program in function graph several; do
                native/client "$target" "$program" >"$dir/$program.o"
            done
        fi
        (cd "$repo" && scripts/run-linux-fixture.sh "$target" "$dir/program" \
            "$work/app/program.c" "$dir"/{function,graph,several}.o)
    done
    echo "$target objects from both clients passed"
done
# The other object formats only need to be written here.
for target in x86_64-macos aarch64-macos x86_64-windows riscv64+v; do
    mkdir "host/$target"
    host/client "$target" "host/$target"
    native/client "$target" several >"native/$target.o"
    test -s "native/$target.o"
done
# Errors reach the caller as text and a nonzero status.
if host/client pdp11 host 2>host/error; then exit 1; fi
grep -q architecture host/error
if native/client pdp11 graph >native/out 2>native/error; then exit 1; fi
grep -q architecture native/error
echo "Armature clients passed"
