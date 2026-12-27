#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
gcc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -I. -pthread tests/session_save.c -o "$d/test"
"$d/test" "$d"
