# R121 host replay

Use a full checkout with the three historical commits available locally.
Linux on x86-64, g++ with C++20, Python 3, git, taskset, CPUs 2 through 6,
and permission for mprotect and a 4 GiB anonymous virtual mapping are needed.
Use an idle host. The output directory must be new.

```sh
python3 -m unittest discover -s tests -p test_gow2018_r121.py
python3 tests/r121/replay.py /tmp/gow121 3
python3 tests/r121/report.py /tmp/gow121
```

The harness extracts the GC and specialization logic from each snapshot.
It substitutes a controlled clock, fake image metadata, host copy buffers and
CPU render states. It uses the common project copy pool with two workers.
The two workers run on CPUs 2 and 3 individually. The coordinator on CPU 6 also helps drain copies. The writer faults on independent
Linux pages and checks a simulated texture registry after each signal.
Its completion is outside the submit timer. Time spent writing includes
protection changes, scheduling and contention. No shader execution or Vulkan
timing is simulated. The MRT fixture repeats every state once to exercise
the early return. A scan counter makes the branch observable to the compiler.

The R120 baseline uses the current GC and specialization code with all three
new paths disabled. The isolated variants enable the bucket filter, upload
partitioning or deferred MRT scan individually. The combined cases enable
the first two or all three. Each run also exercises batches above the split
limit. The burst subset uses the same seed and frame in every variant,
selected by R117 removal count. Check the complete distribution as well.
Outputs remain local. Absolute time and P99 depend on host scheduling.

Set R121_CROSSOVER=16 when running replay.py to add a within-process
randomized control. Every eight consecutive measured batches switch among
all combinations of the three paths. The final block can be incomplete.
The registry bitmap is maintained in all crossover batches. The last CSV
column gives the bit mask (1 for lookup, 2 for partitioning, 4 for MRT).
Compare similar byte counts separately. The crossover reuses state between
batches and does not replace the identical-seed independent replays.

Set R121_PHASES=1 for a separate instrumented run. Six additional columns
in microseconds follow the mode: enqueue, GC, resource queries, protection
loop, MRT and residual wait for recording after copies. Their sum plus column
9 (copy wait) equals submit wall time within rounding. Enqueue and copy wait
can overlap workers, and the caller may itself execute copy tasks. Neither
is a worker CPU measurement. The protection fixture repeatedly changes the
same 152 host pages. Its 143 iterations on large batches are a synthetic
workload, not a trace of Android page ranges. Never sum worker or writer
times into submission. Use python3 tests/r121/tails.py OUT_DIR to compare
volumes separately. Cross modes have unequal counts. Keep the output outside
OUT_DIR. Do not compare instrumented runs with uninstrumented controls.

Run python3 tests/r121/overlap.py with c3e49fc in local history for an
isolated, randomized four-way comparison on CPU 6. The columns are round,
pages with pending readbacks, registrations per bucket, mode, Protect calls,
atomic sets and elapsed microseconds. Mode bit 0 selects the watcher change.
Bit 1 selects the registry change. Each sample registers 152 buckets and
executes 24 pairs of watcher transitions. No pending readbacks and one
registration per bucket are the negative controls. Registration uses a
preallocated vector fixture. mprotect runs on real Linux pages. This does
not simulate Vulkan, guest remapping, UFFD, or Android timing. The standard
burst replay has no pending readers or duplicate registrations. It cannot
measure the benefits of these changes. The full replay is a regression
control only. Keep timing output private.
