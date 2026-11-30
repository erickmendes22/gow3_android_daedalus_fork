# God of War III — Daedalus Fork · Bionic

**Version: 3.0.0 - Bionic**

[Source for version 3.0.0](https://github.com/erickmendes22/gow3_android_daedalus_fork/tree/ab63209f53442e7e7f025fd09d06198e0c46e102)

[Português (Brasil)](README.md) | **English**

Fork maintained by **erickmendes22 — [Daedalus Emulator](https://www.youtube.com/@daedalusemulator)**, based on [zFitness's Android project](https://github.com/zFitness/gow3_android) and the work of upstream contributors.

## Native Android/Bionic runtime

This version uses **Bionic, Android's native system library**, with **AHardwareBuffer** presentation and Vulkan integration for system or custom drivers.

The game's original **x86-64 code is compiled locally to native ARM64 ahead of time (AOT)**, replacing FEX in this release. The launcher displays compilation progress and starts the game only after the compiled code has been validated. Compatible cached code is reused when possible. The shadPS4-based renderer translates graphics to Vulkan.

A single APK includes independent Snapdragon/Adreno and supported Mali/PanVK rendering paths, selected automatically according to the device.

The project is dedicated to **God of War III Remastered**.

## Main features

- **Driver selection:** system Vulkan, bundled Turnip, compatible PanVK alternatives or custom drivers.
- **Selectable render resolutions**, including 720p, 900p and 1080p.
- **CPU and GPU optimizations**, including uniform buffers (UBO), shader execution, descriptor management, memory allocation and graphics synchronization.
- **Texture cache coherence fixes** in the renderer.
- **Optional graphics patches**, with regional executable validation and additional MSAA 1x and texture LOD options on compatible Adreno devices.
- **Direct PKG installation**, including updates for the selected game.
- **Unified FPS selection:** 30, 60, 120 or 240 FPS, with frame pacing designed to decouple rendering from the display refresh rate.
- **Customizable performance HUD:** FPS, GPU and CPU information, position and size.
- **Switchable Actions and Classic touchscreen controls**, with independent editable layouts.
- **Redesigned English and Brazilian Portuguese interface**, including in-game settings, with automatic system language detection and English fallback.
- **Portuguese game language selection** based on the edition and languages available in the installed files.
- **Save management and log export.**

The actual frame rate depends on hardware, drivers and game settings; the selected FPS is a target, not a guaranteed result.

## Requirements

- **Android 11 or later.**
- **ARM64 — arm64-v8a** device with a CPU meeting the runtime's ARMv8.2 requirements; no root required.
- GPU and driver supporting the Vulkan features required by the runtime. The dedicated Mali/PanVK path requires a compatible Mali CSF GPU and Android 15 or later.
- Your own copy of **God of War III Remastered**.

Patches depend on the game edition and executable version. Regional patch discovery and validation are performed against the installed game; unsupported patches are not applied blindly.

## Installation

1. Download and install the APK from [Releases](https://github.com/erickmendes22/gow3_android_daedalus_fork/releases).
2. Grant the file access permission requested on first launch.
3. Select a folder containing the extracted game or use **Install PKG**.
4. Configure your preferred resolution, patches and driver.
5. Launch the game. On first use or after changes affecting the executable, wait for automatic ARM64 compilation and validation to finish.

Performance varies with the device, driver, resolution and selected effects.

## Credits

- **erickmendes22 / Daedalus Emulator** — fork maintenance and Android adaptations.
- **[zFitness/gow3_android](https://github.com/zFitness/gow3_android)** — Android project used as the base.
- **[ducvd89/Bloodborne-Android](https://github.com/ducvd89/Bloodborne-Android)** — Android/Bionic infrastructure adapted for Vulkan driver loading, AHardwareBuffer presentation, native preparation and dependency builds.
- **[FelipePrado0/gow3_pc](https://github.com/FelipePrado0/gow3_pc)** and **[R-V-L/gow3_pc](https://github.com/R-V-L/gow3_pc)** — upstream projects and port improvements.
- **[deadinside28/bloodborne_pc](https://github.com/deadinside28/bloodborne_pc)** — project underlying the chain of ports.
- **[cuesta4/shadPS4](https://github.com/cuesta4/shadPS4)** and **[the shadPS4 team](https://github.com/shadps4-emu/shadPS4)** — renderer and graphics fixes.
- **[FEX-Emu](https://github.com/FEX-Emu/FEX)** — dynamic x86-64 to ARM64 translation used in earlier versions; retained here as historical attribution.
- **[fexdroid](https://github.com/cobrabm12/fexdroid)** — Android infrastructure used by the original project.
- **kvicken, cuesta4 and illusion0001** — patches and work underlying the resolution, texture, video and frame rate adaptations.
- **[Alpish08/gow3_android_daedalus_fork](https://github.com/Alpish08/gow3_android_daedalus_fork)** — reference implementation for read-only shader uniform buffers (UBO), adapted from [commit 8290c9f](https://github.com/Alpish08/gow3_android_daedalus_fork/commit/8290c9faa91e6997439fa6e5592e87570cd0bce6).
- **[contatg/PistonPort-Android](https://github.com/contatg/PistonPort-Android)** — reference port for Mali performance work, especially on-demand shader indexing and lazy loading of compatible shader metadata.
- **[JICA98/Bachata-S4](https://github.com/JICA98/Bachata-S4)** and **[zenithblue-oss/shadps4-arm64](https://github.com/zenithblue-oss/shadps4-arm64)** — Mali/PanVK compatibility references, including descriptor-set fallbacks, image operations and shader resource handling.
- **[ducvd89/Bloodborne-android-rebuild-tool](https://github.com/ducvd89/Bloodborne-android-rebuild-tool)** — original ARM64 AOT recompiler; the local compiler and native CPU backend in this release build on the adaptations used in [The Last of Us Remastered Android](https://github.com/erickmendes22/tlou-remastered-android).
- **[JICA98/panvk-kbase-android](https://github.com/JICA98/panvk-kbase-android)**, **[MineGraph-bilibili/panvk-Android](https://github.com/MineGraph-bilibili/panvk-Android)** and **[JimVulkan/mali-panvk](https://github.com/JimVulkan/mali-panvk)** — PanVK driver development and bundled alternatives.
- **StevenMXZ, WinNative-Emu and Mesa/Turnip contributors** — bundled drivers and their fixes.

Further attribution is available in the [Bionic runtime notices](tools/android/bionic/NOTICE.txt) and the licenses of the included components.

## Support

**YouTube:** [@daedalusemulator](https://www.youtube.com/@daedalusemulator)  
**Issues and suggestions:** [GitHub Issues](https://github.com/erickmendes22/gow3_android_daedalus_fork/issues)

When reporting a problem, include your device, driver, game version and logs exported by the app.

## License

**GNU GPL v2 or later.** See [LICENSE](LICENSE). Third-party components retain their respective licenses.

No game files are distributed. This project is not affiliated with Sony Interactive Entertainment or Santa Monica Studio.
