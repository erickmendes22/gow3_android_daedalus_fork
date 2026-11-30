# 3.0.0 - Bionic / 2010838
One application, one upgrade identity (com.gow3.android.bionic.ub2), existing signing key. The visible app name is God of War III — Daedalus Fork.

- Snapdragon remains byte-identical to the successful 2010837 APK (a87b1894d4ddb8c424aa160bc679dd196f6313ea); all assets and JNI libraries must match in CI.
- Compatible CSF Mali on Android 15+ selects the complete Mali R30 runtime (13e261fbfbab83847292deb3e8af3fbf0aef2676). Separate native probe, GPU library, native launcher scripts and presenter. PanVK V3 is automatic; V4, 26.3.1, MineGraph and JimVulkan are additional explicit alternatives. Exynos and unsupported GPUs retain system Vulkan route.
- Both runtimes have identical ARM64 compiler, CPU ABI and cache code, and no FEX. Mali uses its selected driver during launcher preflight to keep patch generation identical to gameplay. Both still enforce validated cache before gameplay.
- Both original payloads are SHA-256 pinned and embedded unchanged; the Android installer extracts only the device's matching payload. Shared user settings and saves retain the existing paths. Release APK is larger because both runtimes and drivers are included.
- TOP_LEFT, TOP_CENTER, TOP_RIGHT: zero vertical margin except if actual physical display cutout intersects the HUD. Other anchors remain unchanged.
- CI verifies both native payloads, exact byte parity, no guest content, release identity, and APK zip alignment. Existing signing certificate must be used after build. Device gameplay validation is not implied by host tests.

The two optional Snapdragon-only MSAA/texture LOD controls remain available on Snapdragon; they are not exposed as functional options on Mali R30. The already-retired VRS control is also removed from the in-game dialog. Runtime installation preserves user mods and frame-generation selection as well as existing settings and saves. Updating a separate legacy Mali diagnostic package is not implied: the release retains the UB2 upgrade package.

## Final launcher polish
- Actions and Classic are selectable in Settings and live in the game drawer, without a game restart. Classic includes the always-visible D-pad, two fixed analog sticks, independent L3/R3, and traditional face/shoulder controls. Separate preference namespaces preserve both editable layouts, and switching releases all virtual input.
- Daedalus crimson, bronze and dark palette for Compose switches, dialogs, selectors, launcher navigation and in-game menu. Real vector icons replace navigation glyphs. Third-party notices are readable from the launcher before runtime extraction, with both original sets of notices preserved verbatim and verified in CI.
- Portuguese and English resource sets are complete and have matching format placeholders; system language selects Portuguese on Portuguese devices and falls back to English elsewhere. Explicit English/Portuguese preferences override the system. Native menu locale and summaries follow the same choice; Chinese resources remain legacy and are not enabled as a partial language.
