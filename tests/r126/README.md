# R126 host regression checks

Run in a full Git checkout on Linux with CPUs 6 and 7 available, Python 3 and a C++20 compiler.
Supply private R123 android-game.log files individually. Use a fresh output directory.

    python3 tests/r126/replay.py /tmp/replay126 32 native-a.log native-b.log ultra-a.log ultra-b.log
    python3 tests/r126/report.py /tmp/replay126
    python3 tests/r126/barriers.py
    python3 tests/r126/fsr.py /path/to/pinned-sdk-modules
    python3 tests/r122/tracker.py
    python3 tests/r125/replay.py /tmp/combined126 3

The reader separates windows by geometry (1800–2499 and 2500+ draws/frame).
Only the mixed stress group includes compiles. Packet counts come from pipelined draws/s
divided by FPS. Drain counts and time shares are rounded per frame. All profile data
including the measured thread time stays in the output directory. Do not publish it.

The replay runs the overlaid DrawPipe with a synthetic descriptor workload and a mock
Vulkan sink. Compare paired deltas in one scenario. Scenario 0 distributes packets evenly.
Scenario 2 weights queue depths by wait shares. Scenario 1 inserts timed waits from the log
for sensitivity only. It cannot establish frame savings. FIFO and payload hashes must agree.
Mode bits are R125 descriptor packing (1), fast incompatible layouts (2), and experimental
IB parking (4). Mode 3 is the default path. Mode 0 is a component control, not an entire
historical binary. Compare 1 to 3 to isolate the new descriptor logic. The separate ring
test compares compact and unmodified strides with zero and 128 excess reserved bytes.
These tests overlap. Do not sum their times. Host P99 is scheduling sensitive.

GOW126_PARK_IB=1 opts into indirect waits. GOW126_NO_AXIS=1 disables axis sharing.
The FSR test checks symbolic coordinates, the generated patch table, module selection
and retry with a mock driver. Install spirv-val for full validation. Barrier checks exercise
the dispatch decisions only. GPU savings require timestamps on a compatible Vulkan target.
