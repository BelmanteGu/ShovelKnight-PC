#!/usr/bin/env bash
# Shovel Knight, the native Linux build (recompiled; no Wine). Build it first: see README.md.
# SK_WINDOWED=1 keeps it in a window; SK_FPS=1 prints the frame rate.
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$HERE/private/build/shovelknight" "$HERE/game" "$@"
