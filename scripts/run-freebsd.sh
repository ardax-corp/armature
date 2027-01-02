#!/bin/sh
# Run in a FreeBSD guest with the artifacts from check-freebsd.sh.
set -eu
cd "$(dirname "$0")/.."
case $(uname -m) in
    amd64) arch=x86_64 ;;
    arm64|aarch64) arch=aarch64 ;;
    *) exit 2 ;;
esac
dir=target/freebsd/$arch
cc -O2 -DNATIVE_TEST tests/data.c "$dir/data.o" -o "$dir/data"
"$dir/data"
c++ -std=c++17 -O1 -fasynchronous-unwind-tables tests/graph_cleanup.cpp "$dir/graph.o" -lgcc_s -o "$dir/graph"
"$dir/graph"
cc -O2 -Wall -Wextra -Werror -c runtime/linux_jit.c -o "$dir/jit.o"
cc -O2 -Wall -Wextra -Werror -c runtime/linux_frames.c -o "$dir/frames.o"
c++ -std=c++17 -O1 -Iruntime -I"$dir" tests/jit_cleanup_image.cpp \
    examples/jit_cleanup_host.cpp "$dir/jit.o" "$dir/frames.o" -lgcc_s -o "$dir/cleanup"
"$dir/cleanup" "$dir/cleanup.image"
echo "FreeBSD $arch object, JIT and exception cleanup passed"
