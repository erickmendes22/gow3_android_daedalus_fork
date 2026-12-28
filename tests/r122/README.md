# GOW 2018 R122 host checks

Run with a complete checkout and all commit objects from revisions.py available,
including the separate R121 history. Linux, GCC and access to logical CPU 6
are required. Keep inputs and output private, outside the checkout.

    python3 tests/r122/clamp.py > /tmp/clamp.csv
    python3 tests/r122/coverage.py /path/to/logs/work55 /path/to/modules /tmp/session.trace > /tmp/session.csv
    python3 tests/r122/weighted.py /tmp/session.trace > /tmp/weighted.csv
    python3 tests/r122/summary.py /tmp/weighted.csv > /tmp/summary.csv

The modules directory contains ref.out and single with the permutation-zero
files named by eight-digit program suffix plus _0. Use a distinct trace name
for each capture. The coverage columns are frame, draw and dispatch count,
calls with all identified stages matched and guest descriptor references
from available stages. The count excludes special buffers and counts multiple
typed aliases of a binding once. It is not an observed clamp invocation count.
Empty buffers, ring reuse, repeated checks, missing names and hash collisions
can all affect the mapping. Grouped Work55 rows are not a command trace.

The weighted test replays identical descriptor counts against each revision's
runtime_memory.c. Every (stage, program suffix, binding) is assigned a synthetic
mapping shared across its uses in a frame. Six seeds vary that assignment.
The four address pools and 512-byte queries are sensitivity tests. Cold means
first pass after a table generation change. Warm means 39 subsequent passes.
This describes the VMA cache only, not graphics pipelines. The timer records
thread CPU time, excluding input parsing and generation. No Android or GPU
timing is implied. Compare identical sessions, frames, seeds and address pools.
The direct clamp test covers holes, reservations, adjacent mappings, and
generation changes from a separate writer. The new cache uses 6 KiB per
thread on 64-bit builds.
