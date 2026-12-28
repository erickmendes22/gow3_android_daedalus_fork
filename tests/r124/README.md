# GOW 2018 renderer host checks

Use a Linux checkout with GCC C++20, Python 3, git and taskset. The R123
commit in core.py must be accessible with git show. A verified exported
R123 source directory can instead be supplied via R124_BASE. The tests
only compile small host programs. No device, shader files or APK required.

```sh
python3 -m unittest discover -s tests -p test_gow2018_r124.py
python3 tests/r122/overlay.py
python3 tests/r122/tracker.py
python3 tests/test_gow2018_r123.py
taskset -c 6 python3 tests/r124/core.py 2747 2 4 > /tmp/core124.csv
python3 tests/r124/heavy.py /tmp/heavy124-new 4
python3 tests/r124/report.py /tmp/heavy124-new
```

The core arguments are draw count, layout run length and number of changed
32-bit words per draw (1 to 32). Omit the third to include repeated payloads.
The program checks the tree against a linear reference and compares descriptor
masks, payloads and fallback transitions with the baseline. It reconstructs
each 128-byte push on a CPU and checks every byte. CSV columns are round,
mask, draws, thread CPU microseconds, descriptor writes, overlaps, push
bytes, push commands, copy regions. Core bits 1, 2, 4 and 8 select tree
recycling, descriptor comparison, push range reuse and region packing.
Descriptor scratch-list compaction is tested separately for correctness.

The heavy test requires cores 2 through 6, a fresh output directory,
mprotect and 4 GiB of virtual address space. It uses the project's copy queue,
extracted GC and specialization code, synthetic dirty buffers, a separate
faulting writer and the core loop. The host fixtures derive from the R121
harness. The label 120 in those extraction helpers selects current checkout
code, shared across the eight cases. Columns are seed, frame, bytes, evictions,
specialization hits, preparation, recording, writer, copy wait, total wait,
submit elapsed, simulated occupancy percent, registry locks, coordinator CPU,
case, checksum, case. Times are microseconds. Heavy bits 1, 2 and 4 select
the page filter, host partitioning and the entire renderer core group.
The baseline is case 0 and all changes are case 7. Cases must agree on the
workload, evictions and specialization hits. The writer is joined after the
submit timer. Results depend on CPU placement, thermal state and scheduling.
Do not add overlapping intervals or extrapolate GPU duration from byte counts.

The source memory copy uses memcpy, with VMA flush cost omitted. Occupancy
and pointer layouts are synthetic. The test does not reconstruct guest
instruction order or execute Vulkan commands. GOW121_LEGACY_UPLOAD and
GOW121_LEGACY_FAULT independently disable the imported paths in the renderer.
The APK version and production workflow branch remain unchanged.
