# GoW 2018 Android experimental Mali path

Based on gow2018-android at a787280a99171f16abb3cbfae5948749dcc64c6b.
Adapted from the GoW3 PanVK preflight port at 1d98fa8b9adfed0455e372cf6ba236fd3aeb9f6a.

## Driver selection

Use the GPU driver import control with the Android arm64 PanVK ZIP on Android 15 or later.
The signed Mali APK bundles PanVK. Auto installs the verified
GoW3 PanVK-android-v3.2-universal-2a9358a.zip package and reuses the private installation by
its archive SHA-256. System remains selectable. A matching model is an eligibility
check only. The launcher checks the Mali node, KGSL, SoC and GLES renderer before
selecting recognized CSF PanVK packages. The Vulkan system driver has separate capabilities.

## Vulkan

ARM drivers missing sparse buffer residency use dedicated zeroed allocations. Migration
retains the previous buffers for outstanding commands, copies resident blocks and
repoints the GPU address table. The GoW3 cumulative budget guard is 1536 MiB including
superseded buffers. Long runs may hit this limit. Retirement after completion needs
device testing. Check the ARM Vulkan log for the selected path.

R149 keeps native push descriptors when available. On devices without push,
guest pipelines use the descriptor heap and host passes allocate ordinary
sets per retired command buffer. Offline and live compilation share a shader
profile bit for pulling guest v1/v2 step-rate attributes when the hardware
divisor feature is missing. ARM still requires robust buffer and image access.
Without native null descriptors the renderer supplies initialized resources.
Writable sinks cannot guarantee discarded writes or MSAA null semantics.
The GOW149 boot log identifies the selected capabilities.

ARM upload and scratch rings rotate by submission tick, preserving range
watches within a tick. Eligible color targets omit speculative storage until
a GPU-preserving upgrade is needed. BC blocks remain compressed. A driver
which cannot sample BC at all still needs a compatible decoder. No lossy
conversion is enabled. A lost PanVK device ends the isolated process after
the terminal trace. This does not resume the interrupted session.
Check initialization, first draw, offline cache restore, frame presentation,
scene changes and memory growth on a real device before treating this as playable.

## Host checks

Run from the repository root with a JDK and a C++20 compiler.

    python3 -m unittest discover -s tests -p 'test_android_driver*.py'
    python3 -m unittest discover -s tests -p 'test_gow2018_mali.py'

The JVM harness simulates Android including EGL and JSON. The C++ harness executes
the migration and DMA methods with simulated device buffers and immediate copies.
Neither exercises an actual Vulkan queue or the Android graphics stack.
