# Deferred Vulkan replay on a Linux host

Use a complete checkout with GCC C++20, Python 3, git and CPUs 2 through 6
available to taskset. Both historical commits in replay.py and r124/core.py
must be accessible to git show. R125_BASE and R124_BASE can instead point
to exported R124 and R123 trees respectively. Use a fresh output directory.

```sh
python3 tests/r125/replay.py /tmp/run125 7
python3 tests/r125/tails.py /tmp/run125
```

Omit the seed count to run only the fast checks. Keep CSVs outside the
repository. No compilation occurs inside a timed interval.

The test applies the Android overlays, extracts the descriptor, vertex,
copy and store branches, and runs the actual chunk allocator and record
methods with stand-ins for Vulkan objects and a synchronous replay sink.
It compares payload hashes against immediate recording after changing
source memory. Additional cases cover crossing a chunk boundary, descriptor
arrays, over-capacity fallbacks, read-only and writable attachment layouts,
and random copy ranges checked against a linear oracle. The store matrix
is a separate correctness check. No GPU execution is simulated.

isolated.csv uses three bits for descriptor packing (1), stream packing
(2), and refining copy conflicts (4). Each round shuffles all combinations.
Each batch contains 2700 draws, 10 or 16 active writes and 1 to 6 changed
streams. Sparse regions deliberately include both real and gap conflicts.
Those frequencies are synthetic. Replay and hashing are outside the timer.

The combined runner extends the R124 Linux fixture including faults, GC
and parallel uploads. Mode 0 exercises the historical R123 subset. Mode 7
retains the R124 paths. Modes 15, 23 and 39 enable the respective bits
individually on top of 7. Mode 63 combines all three. For each frame the
same shuffled permutation assigns a different treatment to each of five
processes. The older GC policy runs in a separate process. The host load
is a controlled stress test, not a trace of command ordering on a phone.

tails.py reports mode, upload MiB (0 pools all sizes), column, pair count,
baseline and candidate medians, median paired saving, and both P99s in ms.
Columns 13, 10, 7 and 9 measure coordinator CPU, elapsed to recorder/copy
completion, writer elapsed and remaining wait respectively. They overlap.
A positive saving means less time. Do not add these columns or extrapolate
them to device frame time. Compare independent seeds and inspect tails.

The renderer defaults to descriptor packing and the read-only depth/stencil
store policy. GOW125_TEST_STREAMS and GOW125_TEST_SPARSE_COPY are compile-time
experiments only. The runner first checks the default configuration, then
enables both experiments to compare the individual and combined paths.
Mode 15 represents default CPU work. Mode 63 includes both experiments.
