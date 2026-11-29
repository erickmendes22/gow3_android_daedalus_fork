# UB2 2010837 — inline ARM64 preparation

- The launcher owns the preparation process and displays weighted real BBR-PROGRESS work counts at the top. Only a validated zero exit publishes 100 percent. No separate compilation Activity.
- Play, direct startup, and in-game restart route through preparation. The game runner accepts only validated current input hashes; a missing or changed cache returns 7 and automatically routes to the launcher for recompilation.
- The existing cache key and --resume remain intact. Identical native images with matching compiler/bundle hashes can seed missing, SHA-verified shard pairs. Changed executable images retain the compiler's global image key; do not bypass it to reuse incompatible objects. All invalidated shards must be compiled.
- The 2010836 native APK is pinned by commit and SHA-256. For the exact allowed launcher and script changes the workflow replaces three runtime scripts, verifies all other runtime members and native/asset hashes, and rebuilds the launcher. Any native change triggers a full build.
- UI labels omit TSO; underlying no-TSO compilation and all A6xx/Turnip/GPU changes remain unmodified.

Artifact recovery: use immutable GitHub Actions artifact 15334887337 and pin its ZIP SHA-256, in addition to the base APK hash, embedded payload hash and source commit. If any of these validations or staging fails, reject reuse and rebuild the current native runtime from the original SHA-pinned release inputs in the same run. Do not relax integrity checks or require another user-triggered build.
