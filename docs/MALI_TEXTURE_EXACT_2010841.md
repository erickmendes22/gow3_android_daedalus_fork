# Mali 2010841 — exact texture dependencies before native build

## Evidence from 2010840

G720 MC7, 1280x720, Bloodframe 2x. In 30 heavy windows (>=1500 draws/frame), median real FPS 16.2 and GPU tick wait cost 33.11 ms/frame. Over the entire trace, texture_cache.cpp:317 reports 14,246 calls and 333,055.914 ms accumulated semaphore wait. Tiny prefetch: 16,320 attempts and 16,318 reused. Sampled accesses: 21 at page+0x850, 13 at page+0x820, one at the four-byte exposure image page+0xc00. The recorded size=8 was a hardcoded fallback, not the decoded instruction width. The legacy watcher release counter did not measure emulated stores; no success/reject messages from the old store path were observed. No PC or opcode was captured for the actual rejected instructions, so the exact rejecting gate is not proven by the trace.

## Changes

Mali source 1929588a60e3e377d40014c77c84c160a0f40cfe. Decode ordinary ARM64 scalar/vector stores and pairs, including offset and pre/post index. Verify the real full byte range, same 4KiB page, mapped writable backing, pending exact overlaps, CPU authority and image registration. Write only after command-owner revalidation; keep watchers active. Preserve old scalar/vector symbols; emulate pairs using actual STP, not two unrelated copies. Unknown/atomic/exclusive/release/unaligned/cross-page instructions retain normal fallback. On a decoded fallback, resolve the actual decoded range. Include readable executable segments of known CPU runtime and libc in the PC gate. Busy try-lock triggers owner revalidation, not automatic conflict. Preserve actual exposure readbacks and all real synchronization. Report separate gate counters and sampled rejected PC/opcode/address outside signal context; distinguish legacy watcher releases from successful exact stores.

Small backing reads use a 64-slot generation-bound per-thread index memo under the existing mapping lock; after <25% hits across 256 probes, bypass for 1024 probes. Larger reads retain binary search. Consecutive immutable UBOs <=512 bytes can skip hashing only after exact byte, alignment and current allocation tick match. No GPU resource content is guessed or skipped.

## Local synthetic tests before build

Exact test: real AArch64 store encodings checked using Clang assembly, 200,000 randomized byte-range checks (198,852 safe, 1,148 rejected), real shared backing with read-only guest view, child write fault preserved and four-byte readback publication verified. 1M decode/classify/backing writes ~19.78 ns/op on the x86_64 host, excludes signal delivery, command-owner scheduling, Vulkan and target ARM64 execution. Actual ARM64 STP variants cross-assembled separately. Test is a model of the exact policy, not end-to-end Android execution.

Backing index: 1M lookups with equality checks, remap/generation/holes, UBO equality and cooldown tests. Three high-locality adaptive runs: 2.48x, 1.58x, 2.05x (median 2.05x). Uniform-random runs: 0.90x, 0.85x, 0.89x, so a residual lookup regression is possible at low locality. The earlier linear memo was discarded. No FPS gain attributed to these synthetic lookup results. Source blobs for the executed tests were checked against the repository versions.

## Conditional performance budget

16.2 FPS baseline = 61.73 ms. If 25%, 50%, 75%, 90% of 33.11 ms of observed tick wait is removed from the frame critical path, theoretical real FPS is 18.71, 22.14, 27.10, 31.32. These are scenarios, not device measurements; overlapping waits and a shifted GPU bottleneck can reduce savings. The 34/35 sample is not a statistically representative proof that 97% of total wait is avoidable.

## Release gate

Rerun synthetic tests before compiling the new Mali GPU library and matching probe. Same package/version name and original upgrade key; increment versionCode to 2010841. Verify original Snapdragon runtime, CPU/AOT, drivers, JNI and static assets remain byte-identical. Device correctness and actual performance remain to be tested after a successful native build. No APK is considered ready merely because the host tests passed.
