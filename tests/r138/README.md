# R138 host checks

Use a Linux host with CPUs 6/7 available, Python 3 and a C++20 compiler. Keep the input logs and output directory private and outside the checkout. Run from the repository root.

    d=$(mktemp -d)/run
    python3 tests/r138/layers.py "$d"
    python3 tests/r138/check.py "$d"
    python3 tests/r138/replay.py "$d/baseline" "$d/candidate" "$d/bench" 24 /path/to/android-game.log /path/to/previous-game.log
    python3 tests/r138/report.py "$d/bench"

The first step applies the Android patches through R137, copies the reference sections and applies R138. The checks use production scheduler loops, watcher logic, warmup pool, bind decisions, push ranges and staging trim with host stand-ins. No Android build or GPU is needed.

The sensitivity replay selects R136 windows with at least 2500 draws/frame. It retains compile counts and times for each window. It does not subtract them from thread time. Each input needs a single GOW127 sample per selected window. Counts are per 300 submission batches, not guaranteed to align to frame boundaries.

The replay models only the waiting component. It reconstructs two service distributions from the same total wait shares and rates. Skew 0 uses equal durations. Skew 1 puts 80 percent of the duration in a fifth of the waits. The mock consumer holds each packet to its deadline. A separate interval uses a host calibration of the logged resume count divided by 300, assuming repeated failed waits across three ready queues. Actual retry counts are unknown on R136. The producer uses CLOCK_THREAD_CPUTIME_ID, elapsed uses steady_clock. Positive differences are savings. CPU and elapsed must be interpreted separately. This does not measure end-to-end frame time, device energy or GPU time.

Mode 0 is R137. Bit 1 enables long release parking, bit 2 enables long register wait parking and bit 4 enables scheduler backoff. Mode 7 combines those three. Mode 15 also enables direct polling. The functional checks exercise label eligibility separately. No credit is added for skipped drains, descriptor reuse or other changes. The mixed and low-compilation profiles must not be pooled.

For device isolation, setting GOW138_NO_BATCH, GOW138_NO_PARK or GOW138_NO_BACKOFF disables that mechanism. Compare GOW138 poll counters, GOW127 resumes, Draw pipe waits, CPU per frame, FPS and P99 at matched load. Reject regressions in elapsed time. Do not publish logs or timings.

## Direct GpuComm checks

Run the following after layers.py and check.py. The optional reference
directory must be a prior run of layers.py and check.py from commit c6d4e12.
Without that directory direct.py only checks behavior.

    python3 tests/r138/direct.py "$d"
    python3 tests/r138/direct.py "$d" "$reference" 100000 200000

The numbers are counts of failed register checks for three queues, rounded
down to a multiple of three. Depth 0 tests a front task, depth 1 adds one
indirect call. Both sides perform the same number of predicate reads with
parking disabled during timing. The host uses thread CPU time. This measures
work per fixed count, not the duration of a wait or a frame. Disable direct
polls with GOW139_NO_DIRECT_POLL. Compare actual resumes plus avoided
resumes against the previous count. Neither count measures elapsed time.

Replay mode 15 adds direct polling to mode 7. For R123 logs replay.py
selects only zero-compile windows and omits the scheduler interval entirely
because R123 lacks the counters. Do not sum these results with direct.py.

For R139, mode 18 isolates the production register wait budget. Mode 31
runs that budget together with release parking, scheduler backoff and
direct polling. Mode 15 retains the earlier register budget for comparison.
Report elapsed and producer CPU separately. A parked producer may be
scheduled later even when its CPU use decreases. Never credit an elapsed
time or FPS improvement based on CPU savings alone.
