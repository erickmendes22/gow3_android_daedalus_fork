# Mali R29 complete source integration

Build base: R28 + exposure prefetch, ring and monotonic timeline fixes. The earlier incomplete R29 failed its obsolete resource source assertion; the new test validates the ring helper and retirement invariant and the randomized fixture remains mandatory.

- Exact SPIR-V optimizer and exact color/depth recipes; no change for unmatched hashes. Guarded alternative vertex pipeline only for qualified direct draws, preserving scalar on rejected modules/pipelines, indirect, motion, square or capture paths.
- Partial/full push descriptor template reuse on Vulkan capability and scalar descriptor schema, bounded allocation, existing draw flush and state cache unchanged. Owned compact recorder constants; no raw deferred stack pointer.
- Optional local ARM64 no-TSO CPU backend alongside default FEX. User selects CPU mode, can compile separately, actual game/update/modules/patches determine cache. Generic SHA-pinned donor tools/backend only; ELF ABI validated during packaging. No user game bytes or compiled game units in APK. FEX-only live code hooks are not installed in AOT mode.
- Same Mali package and development key, versionCode 2010829. Native PanVK paths and pinned drivers preserved.

Preflight runs prior regressions, C++ resource and shader fixtures, synthetic SPIR-V validation, AOT synthetic cache/source tests, launcher compile, and changed NDK translation units before packaging. AOT ABI checks are enforced at packaging, not a claim of device execution. No real Mali FPS, game boot or image equivalence is established by source tests.
