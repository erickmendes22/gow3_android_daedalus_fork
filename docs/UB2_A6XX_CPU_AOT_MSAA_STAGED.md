# A6xx follow-up (not released)

Evidence: user logs GodOfWar3-Logs-20261129-082123 (1).zip and GodOfWar3-Logs-20261128-202655 (1).zip. Both Adreno 640, Mesa Turnip, CUSA01623 01.00, no sparse buffers, 720p, 16 MiB dense arena pages and 768 MiB cap. The FEX heavy windows averaged 18.8 FPS and 32.3 ms estimated processing per frame (draw count multiplied by reported time per draw); GPU tick waiting about 28%, host copy waiting about 10.4%. The AOT log reached gameplay and reported 11845 native units, no unsupported units or logged misses, and 29 FPS across three smaller windows. These are different scenes, not a controlled CPU comparison. No glyph capture in the logs.

Changes:
- Dense A6xx native Turnip direct path gets binding/resource/pipeline memoization and full push descriptor templates. Partial template proliferation and all sparse-only allocation/shader gates remain off. Existing 8 GB memory limits retained. Opt out with GOW3_UB2_A6XX_CPU=0; GOW3_UB2_TURNIP=0 also disables the new device qualification.
- Four-entry exact epoch/tick arena-touch memo; retire invalidation; skip empty retirement scans and avoid the second scan on relocation. Any actual binding redirect invalidates command memoization. Existing command-buffer recycle and semaphore implementations untouched. Fix stage-mask array capacity for four waits.
- Conservative ARMv8.2 HWCAP preflight before AOT compilation and startup. The supplied A640 CPU mask passes. Existing FEX mode stays available: no full-game/device-matrix proof for removal. AOT still uses the existing compiled-unit and image-validation gate.
- Use the new view description after rebind, and verify view and expected backing class before a texture view cache hit. These are concrete source-level defects, not proof of the exact on-device glyph issue.
- Resolve and sample conversion use the actual allocated Vulkan samples. Equal physical counts use a transfer where supported. This fixes the resolve/copy selection, not global MSAA disabling. The existing 1x executable branch is applied only after signature validation and can leave 2x passes, as observed on 2010835. No unverified guest instruction patch or global host sample coercion.
- Add isolated host tests and source regression contracts to CI. Full Android compilation and device testing still required. No FPS target or visual equivalence claimed before tests.

Preserves the preceding staged patch menu cleanup, transparent VRS removal and Turnip A7xx/A8xx gates. No branch update or build from this staging commit.
