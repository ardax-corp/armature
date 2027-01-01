#!/usr/bin/env bash
# Start a 64-bit Windows program with Wine. `--stop` ends the server of the prefix.
# Wine 9 aborts with "free(): invalid pointer" under some environments, so
# pass it a minimal one.
set -euo pipefail
# Ubuntu 24.04 and 26.04. The commands on PATH also look for 32-bit support.
for loader in "${WINE:-}" /usr/lib/wine/wine64 /usr/lib/x86_64-linux-gnu/wine/wine ""; do
    if [[ -x $loader ]]; then break; fi
done
if [[ -z $loader ]]; then
    echo "Install Wine (wine64) or set WINE to its 64-bit loader" >&2
    exit 1
fi
command=("$loader" "$@")
if [[ ${1:-} == --stop ]]; then command=("$(dirname "$loader")/wineserver" -k); fi
exec env -i HOME="$HOME" PATH="$PATH" WINEPREFIX="${WINEPREFIX:-$HOME/.wine-armature}" \
    WINEDEBUG=-all "${command[@]}"
