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

Mode 0 is R137. Bit 1 enables long release parking, bit 2 enables long register wait parking and bit 4 enables scheduler backoff. Mode 7 combines those three. The functional checks exercise label eligibility separately. No credit is added for skipped drains, descriptor reuse or other changes. The mixed and low-compilation profiles must not be pooled.

For device isolation, setting GOW138_NO_BATCH, GOW138_NO_PARK or GOW138_NO_BACKOFF disables that mechanism. Compare GOW138 poll counters, GOW127 resumes, Draw pipe waits, CPU per frame, FPS and P99 at matched load. Reject regressions in elapsed time. Do not publish logs or timings.

For automatic RAM selection and cold queue checks after layers.py, run

    python3 tests/r138/memory.py "$d"
    python3 tests/r138/images.py "$d"
    g++ -std=c++20 -O2 -pthread -I"$d/candidate/gpu/shadps4/video_core/renderer_vulkan" tests/r138/stall.cpp -o "$d/stall"
    for p in 8 12 stock; do GOW138_RAM_PROFILE=$p "$d/stall" </dev/null; done

The host harness injects each profile directly. Android selects it from MemTotal.
For a private replay replace /dev/null with one driver duration per line in microseconds.
The harness uses 1/10 durations, four outstanding jobs and ordered consumption.
It does not simulate driver contention, guest loading, or device frame time.
