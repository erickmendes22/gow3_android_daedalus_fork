#!/system/bin/sh
# Experimental Android/Bionic runtime. No Debian, X server or Linux loader.
set -eu
files=${FXD_FILES:?FXD_FILES must identify the app private files directory}
action=${1:-game}
case "$action" in game|precompile|vulkan) ;; *) echo "Invalid Bionic action: $action" >&2; exit 2 ;; esac
base="$files/gow3port"
runtime="$base/arm64"
python="$runtime/python/bin/python3.13"
export HOME="$files/home/gow3port" TMPDIR="$base/tmp" XDG_RUNTIME_DIR="$base/tmp"
export PATH=/system/bin
export LD_LIBRARY_PATH="$runtime/lib:$runtime/python/lib"
export PYTHONHOME="$runtime/python" PYTHONPATH="$base/scripts" PYTHONUTF8=1
export FEX_APP_CONFIG_LOCATION="$HOME/.fex-emu/" FEX_APP_DATA_LOCATION="$HOME/.fex-emu/" FEX_APP_CACHE_LOCATION="$HOME/.cache/fex-emu/"
export GOW3_BIONIC_RUNNER="$base/run-bionic.sh"
export GOW3_CONFIG="$base/gow3.ini"
mkdir -p "$TMPDIR" "$HOME/.fex-emu" "$HOME/.cache/fex-emu" "$base/user" "$base/logs"
[ -f "$GOW3_CONFIG" ] || cp "$base/gow3.default.ini" "$GOW3_CONFIG"
setting() { sed -n "s/^$1=//p" "$GOW3_CONFIG" | tail -n 1; }
chip=$("$runtime/bin/kgsl-chip-id" 2>/dev/null || true)
export GOW3_ANDROID_PORT=1 GOW109_SURFACES=1 GOW109_CACHE=1
# R138 RAM selection. MemTotal excludes swap and Android virtual RAM.
ram_profile() {
    case "$1" in ''|*[!0-9]*) echo stock; return ;; esac
    if [ "$1" -gt 0 ] && [ "$1" -le 9437184 ]; then echo 8
    elif [ "$1" -gt 9437184 ] && [ "$1" -le 13631488 ]; then echo 12
    elif [ "$1" -gt 13631488 ] && [ "$1" -le 17825792 ]; then echo 16
    else echo stock; fi
}
ram_kib=
if [ -r /proc/meminfo ]; then
    while read -r key value unit; do
        if [ "$key" = MemTotal: ]; then ram_kib=$value; break; fi
    done < /proc/meminfo || :
fi
GOW138_RAM_PROFILE=$(ram_profile "$ram_kib")
export GOW138_RAM_PROFILE
echo "GOW138 RAM auto profile=$GOW138_RAM_PROFILE MemTotal_KiB=${ram_kib:-unknown}"
# One immutable selection for both cache warmup and game startup.
resolution=$(setting render_resolution)
# Migrate obsolete UI presets identically in warmup and gameplay.
if [ "${GOW3_ANDROID_PORT:-0}" = 1 ]; then
    case "$resolution" in
        1920x1080|1080p) resolution=native ;;
        1280x720) resolution=720p ;;
        960x540) resolution=540p ;;
        640x360) resolution=360p ;;
        fsr720q|fsr720p|fsr1080q|fsr1080p) resolution="gsr${resolution#fsr}" ;;
        fsr720b|fsr720e|gsr720b|gsr720e|854x480|480p|752x424|754x424|424p) resolution=720p ;;
    esac
fi
unset GOW129_VIEWPORT GOW2018_GSR2 GOW2018_FSR GOW3_RENDER_RES GOW3_OUTPUT_RES GOW2018_FSR_PRESET
# Settings predating named presets may still contain pixel dimensions.
case "$resolution" in
    854x480|480p) resolution=fsr720b ;;
    752x424|754x424|424p) resolution=fsr720e ;;
esac
selection=$resolution
case "$selection" in
    gsr720q|gsr720b|gsr720e|gsr720p|gsr1080q|gsr1080p)
        export GOW2018_GSR2=1
        resolution="fsr${selection#gsr}" ;;
esac
profile129=$resolution
export GOW3_UPSCALER=none GOW3_FSR1=0 GOW3_RCAS=0
case "$resolution" in
    fsr720q)  resolution=540p; export GOW2018_FSR=1 GOW3_RENDER_RES=960x540 ;;
    fsr720b)  resolution=480p; export GOW2018_FSR=1 GOW3_RENDER_RES=854x480 ;;
    fsr720e)  resolution=424p; export GOW2018_FSR=1 GOW3_RENDER_RES=754x424 ;;
    fsr720p)  resolution=360p; export GOW2018_FSR=1 GOW3_RENDER_RES=640x360 ;;
    fsr1080q) resolution=720p; export GOW2018_FSR=1 GOW3_RENDER_RES=1280x720 ;;
    fsr1080p) resolution=540p; export GOW2018_FSR=1 GOW3_RENDER_RES=960x540 ;;
esac
if [ "${GOW2018_FSR:-0}" = 1 ]; then
    # The GOW2018 path consumes guest velocity, not the legacy camera estimator.
    export GOW2018_FSR_PRESET="$selection" GOW3_UPSCALER=fsr3
    case "$profile129" in
        fsr720q|fsr720b|fsr720e|fsr720p) export GOW3_SCREEN_W=1280 GOW3_SCREEN_H=720 ;;
        *) export GOW3_SCREEN_W=1920 GOW3_SCREEN_H=1080 ;;
    esac
    export GOW3_OUTPUT_RES="${GOW3_SCREEN_W}x${GOW3_SCREEN_H}"
    echo "GOW2018 temporal $selection requested $GOW3_RENDER_RES -> $GOW3_OUTPUT_RES"
fi
# Native modes have no GOW3_RENDER_RES. Give the guarded sky fix the
# actual viewport without turning the temporal renderer on.
case "$resolution" in
    540p) export GOW129_VIEWPORT=960x540 ;;
    480p) export GOW129_VIEWPORT=854x480 ;;
    424p) export GOW129_VIEWPORT=754x424 ;;
    360p) export GOW129_VIEWPORT=640x360 ;;
esac
unset GOW2018_UBWC54 GOW2018_TRAFFIC55 GOW2018_WORK55
turnip=${GOW3_BIONIC_DRIVER:-auto}
# A KGSL chip id identifies Adreno. Mali and Xclipse have no KGSL device.
# gen8 remains the on-disk name to preserve driver and pipeline cache identity.
case "$turnip" in
 auto|gen8|adreno7xx)
    case "$chip" in
        0x0|0x00000000|*[!0-9a-fA-Fx]*) turnip=system ;;
        0x?*) turnip=gen8 ;;
        *) turnip=system ;;
    esac ;;
 system|custom) ;;
 *) echo "Invalid Bionic driver selection: $turnip" >&2; exit 2 ;;
esac
unset VK_DRIVER_FILES VK_ICD_FILENAMES VK_LAYER_PATH GOW3_LSFG LSFG_CONFIG GOW3_LSFG_STATE_FILE GOW3_LSFG_LIB
if [ "$turnip" = gen8 ]; then
 export GOW3_VULKAN_DRIVER="$runtime/drivers/$turnip/libvulkan_freedreno.so"
 [ -f "$GOW3_VULKAN_DRIVER" ] || { echo "Bundled $turnip driver is missing" >&2; exit 2; }
elif [ "$turnip" = custom ]; then
 custom=${GOW3_CUSTOM_VULKAN_DRIVER:-}
 case "$custom" in "$files"/gpu-drivers/*/*.so) ;; *) echo 'Invalid custom driver path' >&2; exit 2 ;; esac
 [ -f "$custom" ] || { echo 'Selected custom driver is missing; select a driver in Settings' >&2; exit 2; }
 export GOW3_VULKAN_DRIVER="$custom"
 # Companion libraries supplied in the package resolve beside the selected driver.
 export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:${custom%/*}"
else unset GOW3_VULKAN_DRIVER; fi
echo "Bionic Vulkan selection: $turnip${GOW3_VULKAN_DRIVER:+ ($GOW3_VULKAN_DRIVER)}"
# Recognize the R59F companion profile even if the import ZIP is repacked.
# Only for a driver explicitly selected by the user; the complete profile markers
# are checked together. Unrelated custom drivers keep the existing safe layout.
profile59=0
# Keep cache recovery separate from game data, saves and readback selection.
# Only run before the game, never on the launcher's Vulkan capability probe.
if { [ "$action" = game ] || [ "$action" = precompile ]; } &&
   { [ "$turnip" = custom ] || [ "$turnip" = gen8 ]; }; then
    if [ "$turnip" = gen8 ]; then
        custom="$GOW3_VULKAN_DRIVER"
        driver_key=1eca44a476b99fac62eaa96a7122479d845922bed57c23509fa0521e4c81b1ed
    else
        driver_dir=${custom%/*}
        # Actions bundles have an extra install/ between the ZIP digest and library.
        if [ "${driver_dir##*/}" = install ]; then driver_dir=${driver_dir%/*}; fi
        driver_key=${driver_dir##*/}
    fi
    if grep -aFq 'GOW59F compiler total=' "$custom" &&
       grep -aFq 'GOW59D_MRT5 passes=' "$custom" &&
       grep -aFq 'GOW54 UBWC' "$custom" &&
       grep -aFq 'GOW55 UCHE' "$custom"; then
        profile59=1
        echo 'GOW59F companion profile detected'
        if grep -aFq 'GOW60 compiler mode=' "$custom"; then
            echo 'GOW60 companion portable compiler detected'
            if grep -aFq 'GOW61 compiler total=' "$custom"; then
                echo 'GOW61 companion search compiler detected'
                if grep -aFq 'GOW62 compiler total=' "$custom"; then
                    echo 'GOW62 companion work reduction compiler detected'
                fi
            fi
        fi
    fi
    # Keep the old layout with any other imported ZIP for paired device tests.
    if [ "$driver_key" = "b04b4a7c161f7aeb4e2cc4c942ca00235cce4c5f47bac0aa58e2f6b46c308297" ] || [ "$driver_key" = "56166d0d906f9540df2781685a5d73123d921626f573e4b149423773eb9cd974" ] || [ "$profile59" = 1 ]; then
        export GOW2018_UBWC54=1
        echo "GOW56 compatible driver"
    fi
    case "$driver_key" in
        ''|*[!0-9a-fA-F]*) driver_key= ;;
    esac
    if [ "${#driver_key}" = 64 ]; then
        previous="$files/diagnostics/logs/previous-game.log"
        gpu_root="$files/gpu-recovery/$driver_key"
        level=0
        if [ -f "$gpu_root/isolated" ]; then level=1; fi
        if [ -f "$gpu_root/cold" ]; then level=2; fi
        if [ "$action" = game ] && [ -r "$previous" ] &&
           grep -Fq "Host fault (signal 11) in $custom+" "$previous" &&
           grep -Fq "Exit 139" "$previous" &&
           ! grep -Fq 'GOW2018 buffers:' "$previous"; then
            unset GOW109_CACHE
            mkdir -p "$gpu_root"
            if grep -Fq "GOW2018 GPU recovery: level=1 driver=$driver_key" "$previous"; then
                : > "$gpu_root/cold"
                level=2
            elif [ "$level" = 0 ]; then
                : > "$gpu_root/isolated"
                level=1
            fi
        fi
        if [ "$level" != 0 ]; then
            export GOW3_GPU_USER_DIR="$gpu_root/runtime" MESA_SHADER_CACHE_DIR="$gpu_root/mesa"
            mkdir -p "$GOW3_GPU_USER_DIR" "$MESA_SHADER_CACHE_DIR"
        fi
        if [ "$level" = 2 ]; then
            unset GOW109_CACHE
            # Never warm caches that the selected recovery mode bypasses.
            if [ "$action" = precompile ]; then
                echo "Offline preparation skipped: cold recovery active"
                exit 78
            fi
            export GOW3_DRIVER_CACHE=0 GOW3_PIPELINE_CACHE=0 MESA_SHADER_CACHE_DISABLE=true
            export GOW3_GPU_COMPILER_WORKERS=1
        fi
        echo "GOW2018 GPU recovery: level=$level driver=$driver_key pipeline=${GOW3_PIPELINE_CACHE:-1} driverCache=${GOW3_DRIVER_CACHE:-1} workers=${GOW3_GPU_COMPILER_WORKERS:-2}"
    fi
fi
export GOW3_ANDROID_INPUT=1 GOW3_PAD_FILE="$base/android-pad.state" GOW3_PAD_QUIET=1
export GOW3_IME_FILE="$base/ime.request" GOW3_AUDIO_FIFO="$base/audio.fifo"
# Enable only on supported Turnip devices in PipelineCache. Keep the same
# recipe path under a distinct cache key for game and offline preparation.
export GOW3_UBO=2
# R106: all persistent GPU data, including native and offline preparation.
if [ "$action" = game ] || [ "$action" = precompile ]; then
    if [ "$turnip" = system ]; then
        identity=$(getprop ro.vendor.build.fingerprint || true)
        identity="system-$identity-$(getprop ro.build.fingerprint || true)"
    else
        identity=$(sha256sum "$GOW3_VULKAN_DRIVER") || exit 2
        if [ "$turnip" = gen8 ] && [ -n "${driver_key:-}" ]; then
            # Keep the verified R73 import cache on migration. sha256sum
            # includes the original path in the identity. Never load that path.
            [ "${identity%% *}" = "8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f" ] || {
                echo 'Bundled Turnip God of War failed verification' >&2
                exit 2
            }
            identity="custom-$driver_key-${identity%% *}  $files/gpu-drivers/$driver_key/libvulkan_freedreno.so"
        else
            identity="$turnip-${driver_key:-bundled}-$identity"
        fi
    fi
    # Old native pipelines were compiled without the resolution-specific fixes.
    case "$selection" in 360p|540p) identity="$identity-viewport129" ;; esac
    identity="$identity-gow131-ubo${GOW3_UBO:-2}"
    key=$(printf '%s\n' "$identity" "${selection:-720p}" "${resolution:-720p}" "${GOW3_OUTPUT_RES:-native}" "${level:-0}" | sha256sum)
    key=${key%% *}
    [ "${#key}" = 64 ] || exit 2
    export GOW131_CACHE_ID="$key"
    root106="$files/gpu-r106/$key"
    export GOW3_GPU_USER_DIR="$root106/runtime" MESA_SHADER_CACHE_DIR="$root106/mesa"
    mkdir -p "$GOW3_GPU_USER_DIR" "$MESA_SHADER_CACHE_DIR"
    echo "GOW106 GPU cache key=$key preset=${selection:-720p} driver=$turnip"
fi
export GOW3_PRESENT_SOCKET="$base/present.sock"
export GOW3_BACKGROUND_WARMUP=0
# The companion Turnip compiler checks presence, not the value. Keep
# a conservative default through the Vulkan probe. Select R73 only for the real process.
unset GOW2018_IR3_83 GOW137_ORDERED GOW137_INCREMENTAL
unset GOW60_DISABLE_PORTABLE GOW61_DISABLE_SEARCH GOW62_DISABLE_WORK
# A first-use draw must be submitted even when the profile is cold. Preserve
# cached pipelines and parallel pre-launch warmup. Never replay a lost draw.
if [ "$action" = game ]; then
    export GOW3_ASYNC_SHADERS=0 GOW2018_REQUIRE_PIPELINES=1
    # Preserve R106/R107 driver cache identity and the synchronous draw path.
    # Take the base IR3 variant on misses instead of compiling trial variants.
    export GOW60_DISABLE_PORTABLE=1 GOW61_DISABLE_SEARCH=1 GOW62_DISABLE_WORK=1
    echo "GOW108 graphics: sync=1 turnipTrialSearch=off cache key=$key"
fi
if [ "$action" = precompile ]; then
    # A serial rebuild already visits each key. Avoid another search over
    # multiple speculative IR3 variants for every single stage.
    export GOW60_DISABLE_PORTABLE=1 GOW61_DISABLE_SEARCH=1 GOW62_DISABLE_WORK=1
    echo "GOW111 offline: serial=1 preset=$selection policy=pending"
    # Offline warm-up uses Turnip serially. The last saved-cache run crashed in
    # V41 while six warm-up workers and the old driver cache were active.
    export GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0
    export GOW3_GPU_COMPILER_WORKERS=1 GOW3_DRIVER_CACHE=1 GOW3_PIPELINE_CACHE=1
    export GOW3_DRIVER_CACHE_LOAD=0
    unset MESA_SHADER_CACHE_DISABLE
    export GOW3_PRECOMPILE_ONLY=1 GOW3_PRECOMPILE_RESULT="$files/diagnostics/pipeline-precompile.result"
    mkdir -p "$files/diagnostics"
    rm -f "$GOW3_PRECOMPILE_RESULT" "$GOW3_PRECOMPILE_RESULT.tmp"
    echo 'GOW2018 offline pipeline compilation: built-in and saved pipelines; guest eboot will not run'
else
    if [ "${level:-0}" = 2 ]; then
        export GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0
    else
        export GOW3_PARALLEL_WARMUP=1
    fi
    echo "GOW2018 default warm-up: parallel=$GOW3_PARALLEL_WARMUP"
fi
export GOW2018_FILTER_ALPHA=1 GOW2018_FILTER_ADD=1
export GOW2018_BATCH_BUFFERS=1
export GOW3_READBACK_LINEAR=0 GOW3_READBACKS=0 GOW2018_ASYNC_FAULT=0 GOW2018_BALANCED=0
export GOW2018_LIGHT_MASK=1 GOW2018_HDR_PIPELINE=1 GOW2018_PREFETCH=0
export GOW2018_CONST1K=0 GOW2018_UPLOAD=0 GOW2018_BATCH4=0 GOW2018_LABELS=0 GOW2018_IB=0 GOW2018_URGENT=0
if [ "$action" = game ] && [ "$GOW2018_BALANCED" = 0 ]; then
    export GOW2018_LABELS=1
    # Only top-level compute IBs with tracked, CPU-owned command memory.
    if [ "${GOW127_NO_IB:-0}" != 1 ]; then
        export GOW2018_IB=1
    fi
fi
export GOW2018_INLINE_CONSTANTS=1 GOW3_DRAW_PIPE=1
affinity_profile=5
export GOW3_AFFINITY_PROFILE="$affinity_profile"
affinity_name='GpuComm 6 / DrawRec 7 / VkRecorder 0-5'
# The game-specific sampler cap is the only user-facing anisotropy setting.
export GOW3_ANISOTROPY=0 GOW3_FRAMES_AHEAD=2
echo "GOW2018 thread affinity: profile=$affinity_profile ($affinity_name)"

export GOW3_PIPE_SPIN_US="${GOW3_PIPE_SPIN_US:-5}"
export GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-0}"
export GOW61_TRACE="${GOW61_TRACE:-0}"
export GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-1024}"
[ -r "$runtime/parallel/libgow3gpu.so" ] || { echo 'Missing graphics runtime' >&2; exit 2; }
export LD_LIBRARY_PATH="$runtime/parallel:$LD_LIBRARY_PATH"
echo "GOW2018 readback: mode=$GOW3_READBACKS linearImages=$GOW3_READBACK_LINEAR asyncFault=$GOW2018_ASYNC_FAULT prefetch=$GOW2018_PREFETCH balanced=$GOW2018_BALANCED lightMask=$GOW2018_LIGHT_MASK hdrPipeline=$GOW2018_HDR_PIPELINE"
echo "GOW2018 buffers policy: prefetch=$GOW2018_PREFETCH drawPipe=$GOW3_DRAW_PIPE pipeSpin=${GOW3_PIPE_SPIN_US}us prepWorkers=$GOW3_PREP_WORKERS extraKiB=192 inline=1 renderer=0.1.0 ubo=$GOW3_UBO ib=$GOW2018_IB"
echo "GOW2018 CPU memory fault window: ${GOW3_FAULT_WINDOW} KiB (scene-calibrated; override for A/B)"
echo "GOW61 CPU counters: trace=$GOW61_TRACE (set GOW61_TRACE=1 to collect per-draw push/descriptor counts)"
export GOW2018_FILTER_GEOMETRY=1 GOW3_DEFERRED_READBACK=1 GOW2018_WAIT_SITES=1

echo "GOW2018 effects: filterAlpha=$GOW2018_FILTER_ALPHA filterAdd=$GOW2018_FILTER_ADD geometry=$GOW2018_FILTER_GEOMETRY deferred=$GOW3_DEFERRED_READBACK"
case "$turnip" in
 gen8) use_tu=1 ;;
 custom) case "$custom" in *libvulkan_freedreno*.so|*turnip*.so) use_tu=1 ;; *) use_tu=0 ;; esac ;;
 *) use_tu=0 ;;
esac
# Scope the CSF profile to the verified GoW3 Bachata archive, including offline launches.
case "${GOW3_VULKAN_DRIVER:-}" in
 */68d4eccc1442cb0bef08228c90127388e68bf6087898abc492c717b9a06ca61f/libvulkan_panfrost.so)
    export PANVK_KBASE_GPU_SEMAPHORE_WAITS=0 PANVK_KBASE_THREADED_SUBMIT=0
    export GOW3_FRAMES_AHEAD=1 GOW3_GPU_COMPILER_WORKERS=1 GOW3_PARALLEL_WARMUP=0
    export GOW3_ASYNC_SHADERS=0 GOW3_VK_MAX_IN_FLIGHT=2 GOW_MALI148=1
    export GOW3_MALI_CPU_PRESENT="${GOW3_MALI_CPU_PRESENT:-1}"
    echo "GOW148 Bachata 3.2 action=$action waits=0 threaded=0 framesAhead=1 limit=2 cpuPresent=$GOW3_MALI_CPU_PRESENT"
    ;;
esac
export GOW2018_SHADER_TABLES=0
echo "GOW2018 profile: turnip=$use_tu shaderTables=$GOW2018_SHADER_TABLES readbacks=$GOW3_READBACKS TU_DEBUG=${TU_DEBUG:-unset} orderedSplit=0"
# Preserve the validated R42 path even when a stale DMA preference exists.
unset GOW2018_SELECTIVE_VRS55 GOW2018_EXPAND56 GOW2018_MATERIAL_VRS
export GOW3_DIRECT_MEMORY_ACCESS=0 GOW2018_MATERIAL_VRS=0 GOW3_GPU_PROFILE=0
if [ "$action" = game ]; then
    if [ "$(setting gow2018_gpu_timing)" != 0 ]; then export GOW3_GPU_PROFILE=1; fi
fi
echo "GOW2018 GPU tracking: timing=$GOW3_GPU_PROFILE dma=$GOW3_DIRECT_MEMORY_ACCESS"
export GOW3_COPY_GPU_BUFFERS=1
unset GOW2018_SPV_DIR
rm -f "$files/diagnostics/r49-shaders/include"
export GOW2018_CAPTURE_DIR="${GOW2018_CAPTURE_DIR:-$files/diagnostics/logs/gpu-capture}"
if [ "$action" = game ] || [ "$action" = precompile ]; then
    unset GOW2018_SCHEDULE57 GOW2018_LAYOUT57
    if [ "${driver_key:-}" = "56166d0d906f9540df2781685a5d73123d921626f573e4b149423773eb9cd974" ] || [ "$profile59" = 1 ]; then
        export GOW2018_SCHEDULE57=1
    fi
    render57=$resolution
    unset GOW2018_TILES58 GOW95_SKY_720 GOW148_SKY_NATIVE
    # Only sky recovery needs this size. Do not enable the 720p tile/layout paths.
    if [ "$render57" = native ]; then
        export GOW95_SKY_720=1 GOW148_SKY_NATIVE=1920x1080
    fi
    if [ "${render57:-720p}" = 720p ] || [ -n "${GOW129_VIEWPORT:-}" ]; then
        export GOW2018_TILES58=1
        export GOW95_SKY_720=1
    fi
    echo "GOW58 tiles=${GOW2018_TILES58:-0}"
    if [ "${render57:-720p}" = 720p ] || [ -n "${GOW129_VIEWPORT:-}" ]; then
        export GOW2018_LAYOUT57=1
    fi
    echo "GOW57 schedule=${GOW2018_SCHEDULE57:-0} layout=${GOW2018_LAYOUT57:-0}"
fi
if [ "$action" = game ]; then
    workdir="$files/diagnostics/logs/work55"
    mkdir -p "$workdir" && rm -f "$workdir"/work55-*.csv "$workdir"/work55-*.csv.tmp
    if [ "$GOW3_GPU_PROFILE" = 1 ] && [ -d "$workdir" ]; then
        export GOW2018_WORK55="$workdir"
        if [ "${driver_key:-}" = "56166d0d906f9540df2781685a5d73123d921626f573e4b149423773eb9cd974" ] || [ "$profile59" = 1 ]; then export GOW2018_TRAFFIC55=1; fi
        echo "GOW55 work samples enabled, KGSL traffic=${GOW2018_TRAFFIC55:-0}"
    fi
fi
if [ "$action" = game ]; then rm -f "$GOW2018_CAPTURE_DIR/request"; fi
probe="$runtime/bin/gow3-probe"
case "$action" in vulkan) exec "$probe" --vulkan-only ;; esac
out="$base/out"
mkdir -p "$out"
# GOW3_GAME_DIR: the game's folder (eboot.bin, sce_module, sce_sys). Default: gow3port/game.
game=${GOW3_GAME_DIR:-$base/game}
[ -f "$game/eboot.bin" ] || { echo "Game missing: $game (no eboot.bin)" >&2; exit 2; }

# GOW3_PATCH_DIR: an update folder (eboot.bin, sce_sys) laid over the game at start. The merged
# read-only view (scripts/game_update.py) is what prepare/patches/probe use; both dumps stay intact.
update_view=
if [ -n "${GOW3_PATCH_DIR:-}" ]; then
    [ -f "$GOW3_PATCH_DIR/eboot.bin" ] || { echo "Update missing: $GOW3_PATCH_DIR (no eboot.bin)" >&2; exit 2; }
    if ! update_view=$("$python" "$base/scripts/game_update.py" view "$game" "$GOW3_PATCH_DIR" "$out"); then
        echo "Game update: cannot combine the game and its update (see above)" >&2
        exit 2
    fi
    game=$update_view
    echo "Game and update combined from $GOW3_PATCH_DIR" >&2
    trap 'if [ -n "${update_view:-}" ]; then "$python" "$base/scripts/game_update.py" remove "$update_view" 2>/dev/null || true; fi' EXIT
fi


# Diagnose the effective (possibly overlaid) version before native preparation.
"$python" "$base/scripts/gow2018.py" --check-version "$game" "$out"
unset GOW137_WAD
wad_count=0
if [ "${level:-0}" = 0 ] && [ -f "$runtime/bin/gow-wad137" ]; then
    chmod 700 "$runtime/bin/gow-wad137" || true
    if wad=$("$python" "$base/scripts/gow_r73.py" wad137 "$action" "$game" "$base" "$runtime/bin/gow-wad137"); then
        if [ "$action" = precompile ]; then
            wad_count=${wad:-0}
        elif [ -n "$wad" ]; then
            export GOW137_WAD="$wad"
        fi
    else
        echo 'GOW137 WAD preparation unavailable, using normal decoder' >&2
    fi
fi
echo 'GOW 2018 | Checking Vulkan'
"$probe" --vulkan-only || { echo 'Bionic Vulkan driver initialization failed' >&2; exit 4; }
echo 'GOW 2018 | Linking game modules'
"$runtime/bin/gow3-prepare" "$game" "$out"
echo 'GOW 2018 | Checking eboot and patch locations'
fps=$(setting fps_limit)
low=$(setting gow2018_low)
unset GOW111_NO_TAA
if [ "$low" = 1 ]; then
    case "${resolution:-720p}" in
        720p) export GOW111_NO_TAA=1280x720 ;;
        540p) export GOW111_NO_TAA=960x540 ;;
        480p) export GOW111_NO_TAA=854x480 ;;
        424p) export GOW111_NO_TAA=754x424 ;;
        360p) export GOW111_NO_TAA=640x360 ;;
        native) export GOW111_NO_TAA=1920x1080 ;;
    esac
fi
echo "GOW111 TAA patch=$low spatial=${GOW111_NO_TAA:-off}"
fog=$(setting gow2018_fog_off)
shadows=$(setting gow2018_shadows)
reflections=$(setting gow2018_reflections)
ssr=$(setting gow2018_ssr)
export GOW92_VISIBILITY=1
# Keep PM4 conditional rendering off independently of the CPU bounds controls.
export GOW3_PREDICATION=0
# Ignore legacy INI overrides. Camera bounds can suppress required draws.
export GOW94_BOUNDS=0
export GOW92_NO_MIRRORS=0
if [ "$(setting gow2018_no_mirrors)" = 1 ]; then
    export GOW92_NO_MIRRORS=1
    ssr=0
fi
ao=$(setting gow2018_ao)
dof=$(setting gow2018_dof)
model=$(setting gow2018_model_lod)
aniso62=$(setting gow2018_aniso_cap)
mip62=$(setting gow2018_mip_bias)
export GOW2018_SINGLE_MIP="$(setting gow2018_single_mip)"
export GOW62_ANISO_CAP="${aniso62:-0}" GOW62_MIP_BIAS="${mip62:-0}"
echo "GOW62 texture settings anisotropy=$GOW62_ANISO_CAP mip=$GOW62_MIP_BIAS"
"$python" "$base/scripts/gow2018.py" "$game" "$out" "${fps:-60}" "${resolution:-720p}" "${low:-0}" "${fog:-1}" "${shadows:-sun}" "${reflections:-auto}" "${ssr:-1}" "${ao:-1}" "${dof:-1}" "${model:-0}"
echo "GOW94 visibility=$GOW92_VISIBILITY predication=$GOW3_PREDICATION bounds=$GOW94_BOUNDS mirrorsAndSsrOff=$GOW92_NO_MIRRORS"
export GOW3_DMEM_MB=5056 GOW3_VBLANK_HZ=60 GOW3_ENGINE_FPS=60 GOW3_FPS_LIMIT="${fps:-60}"
export GOW2018_IMPORT_LOG=1 GOW3_PRESENT_THREAD=1 GOW3_STALE_READBACK=0 GOW3_FRAME_STATS=1
export GOW3_THREAD_TRACE="${GOW3_THREAD_TRACE:-1}"
echo "GOW2018 CPU thread trace: ${GOW3_THREAD_TRACE} (250 ms /proc sampling; profiler cost logged)"
# R123: the probe above must not select or publish an optimized generation.
unset GOW123_ROOT GOW123_RESTORE
generation=
companion135=0
if { [ "$turnip" = custom ] || [ "$turnip" = gen8 ]; } && [ "${level:-0}" = 0 ] &&
   [ "$profile59" = 1 ] &&
   [ "${identity#custom-$driver_key-}" != "$identity" ]; then
    library123=${identity#custom-$driver_key-}
    # Match the install ZIP and the actual library together. Never adopt
    # offline search for an unknown binary or during recovery.
    case "$driver_key:${library123%% *}" in
        0ca356ef3430fd368e886b039832e97c68aebbd5b52cabbebb714fa4eaaaa412:766422e40800bc53ba0e63b451fa63387fa63b04ed60d37329c1e4504a864885) companion135=73 ;;
        1eca44a476b99fac62eaa96a7122479d845922bed57c23509fa0521e4c81b1ed:8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f) companion135=135 ;;
        bf50eb4269a6a2d08f301a90ce988382068e801fd50e65ff49068e7ded982fe0:8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f) companion135=135 ;;
    esac
    case "${selection:-720p}" in
        720p) ;;
        gsr720q|gsr720b|gsr720e|gsr720p|gsr1080q|gsr1080p) [ "$companion135" = 135 ] || companion135=0 ;;
        *) companion135=0 ;;
    esac
    if [ "$companion135" = 135 ]; then
        export GOW137_INCREMENTAL=1
        export GOW3_PIPELINE_BINARIES=0 GOW3_PIPELINE_BINARY_GLOBAL_KEY=0
        if [ "$action" = game ]; then export GOW137_ORDERED=1; fi
        echo "GOW138 verified R73-135 action=$action ordered=${GOW137_ORDERED:-0}"
    fi
    if [ "$companion135" != 0 ]; then
        exec 9>>"$root106/r73.lock"
        generation=$("$python" "$base/scripts/gow_r73.py" "$action" "$game" "$root106" <&9) || exit 5
    fi
fi
if [ -n "$generation" ]; then
    export GOW123_ROOT="$generation" GOW3_GPU_USER_DIR="$generation/runtime"
    export MESA_SHADER_CACHE_DIR="$generation/mesa"
    export GOW3_PARALLEL_WARMUP=0 GOW3_GPU_COMPILER_WORKERS=1
    export GOW3_PIPELINE_BINARIES=0 GOW3_PIPELINE_BINARY_GLOBAL_KEY=0
    export GOW3_PIPELINE_CACHE=1 GOW3_DRIVER_CACHE=1 GOW3_ASYNC_SHADERS=0
    unset GOW109_CACHE MESA_SHADER_CACHE_DISABLE GOW73_DISABLE GOW74_DISABLE
    unset GOW75_DISABLE GOW76_DISABLE GOW77_DISABLE GOW78_DISABLE
    if [ "$action" = precompile ]; then
        unset GOW60_DISABLE_PORTABLE GOW61_DISABLE_SEARCH GOW62_DISABLE_WORK
        export GOW3_DRIVER_CACHE_LOAD=0
        if [ "$companion135" = 135 ]; then
            if [ -f "$generation/seed137" ]; then
                export GOW3_DRIVER_CACHE_LOAD=1
                echo "GOW137 verified primary reused for incremental precompile"
            fi
            export GOW2018_IR3_83=1
            echo "GOW135 Turnip IR3_83 offline=1 ubo=${GOW3_UBO:-2}"
        fi
        echo "GOW123 R73 offline search=enabled serial=1 generation=${generation##*/}"
    else
        export GOW123_RESTORE=1 GOW3_DRIVER_CACHE_LOAD=1
        echo "GOW123 R73 restore search=off serial=1 generation=${generation##*/}"
    fi
elif [ "$action" = precompile ]; then
    echo "GOW123 standard offline search=off"
fi
cd "$base"
echo "Bionic: driver=$turnip chip=$chip; starting God of War (2018)"
# Only retry an incompatible virtual address layout before starting guest code.
attempt=1
while :; do
    status=0
    # Direct PIE execution can put the executable inside the PRT span.
    # After an incompatible layout let Bionic map it as a shared object.
    # Only exit 86 (before CPU init) is retryable.
    set -- "$probe"
    if [ "$attempt" -gt 1 ] && [ -x /system/bin/linker64 ]; then
        set -- /system/bin/linker64 "$probe"
    fi
    "$@" "$out/boot-linked.bin" --content-profile "$out/content.bin" --patches "$out/patches.bin" \
 --app0 "$game" --user "$base/user" --timeout "${GOW3_TIMEOUT:-0}" || status=$?
    if [ "$status" = 0 ] && [ "$action" = precompile ] && [ -n "$generation" ]; then
        "$python" "$base/scripts/gow_r73.py" publish "$generation" || {
            code=$?
            rm -f "$GOW3_PRECOMPILE_RESULT"
            if [ "$code" = 80 ]; then exit 80; fi
            exit 5
        }
    fi
    if [ "$status" = 0 ] && [ "$action" = precompile ] && [ -f "$GOW3_PRECOMPILE_RESULT" ]; then
        echo "wad_gcn=$wad_count" >>"$GOW3_PRECOMPILE_RESULT"
    fi
    if [ "$status" -ne 86 ]; then exit "$status"; fi
    if [ "$attempt" -ge 96 ]; then
        echo 'GOW2018: PRT guard unavailable after 96 layouts' >&2
        exit 86
    fi
    attempt=$((attempt+1))
    echo "GOW2018: PRT guard retry $attempt/96"
done
