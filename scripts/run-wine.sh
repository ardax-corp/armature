#!/usr/bin/env bash
# Start a Windows program with Wine, the 64-bit loader without a 32-bit half.
# Wine 9 aborts with "free(): invalid pointer" under some environments, so
# pass it a minimal one.
set -euo pipefail
exec env -i HOME="$HOME" PATH="$PATH" WINEPREFIX="${WINEPREFIX:-$HOME/.wine-armature}" \
    WINEDEBUG=-all "${WINE:-/usr/lib/wine/wine64}" "$@"
