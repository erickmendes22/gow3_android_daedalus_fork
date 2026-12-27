#!/bin/sh
set -eu
export TMPDIR="${TMPDIR:-/tmp}"
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
gcc -O2 -std=c11 -ffunction-sections -fdata-sections -I. -Isrc -c tests/session_pool.c -o "$d/pool.o"
g++ -O2 -Wall -Wextra -Werror -std=c++20 -pthread -Wl,--gc-sections tests/session_stop.cpp "$d/pool.o" -o "$d/test"
for i in $(seq 1 "${RUNS:-1}"); do timeout 20 "$d/test"; done
for case in session_cpu session_regions; do
    g++ -O2 -std=c++20 -Wall -Wextra -Werror -pthread "tests/$case.cpp" -o "$d/$case"
    timeout 10 "$d/$case"
done
gcc -std=c11 -Wall -Wextra -Werror tests/session_coordinator.c -o "$d/coord"
"$d/coord"
gcc -std=c11 -Wall -Wextra -Werror tests/session_channel.c -o "$d/channel"
"$d/channel"
gcc -DGOW_SESSION_LAB -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -I. -pthread tests/session_runtime.c -o "$d/control"
timeout 10 "$d/control"
