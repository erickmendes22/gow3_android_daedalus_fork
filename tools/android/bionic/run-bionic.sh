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
unset GOW2018_UBWC54 GOW2018_TRAFFIC55 GOW2018_WORK55
turnip=${GOW3_BIONIC_DRIVER:-auto}
case "$turnip" in
 auto) case "$chip" in 0x44??????) turnip=gen8 ;; 0x07??????|0x43020[01]00|0x43030b00|0x43050a01|0x43050b00|0x43051401) turnip=adreno7xx ;; *) turnip=system ;; esac ;;
 gen8|adreno7xx|system|custom) ;;
 *) echo "Invalid Bionic driver selection: $turnip" >&2; exit 2 ;;
esac
unset VK_DRIVER_FILES VK_ICD_FILENAMES VK_LAYER_PATH GOW3_LSFG LSFG_CONFIG GOW3_LSFG_STATE_FILE GOW3_LSFG_LIB
if [ "$turnip" = gen8 ] || [ "$turnip" = adreno7xx ]; then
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
if { [ "$action" = game ] || [ "$action" = precompile ]; } && [ "$turnip" = custom ]; then
    driver_dir=${custom%/*}
    driver_key=${driver_dir##*/}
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
            mkdir -p "$gpu_root"
            if grep -Fq "GOW2018 GPU recovery: level=1 driver=$driver_key" "$previous"; then
                : > "$gpu_root/cold"
                level=2
            elif [ "$level" = 0 ]; then
                : > "$gpu_root/isolated"
                level=1
            fi
        fi
        case "$(setting gow2018_cold_boot)" in
            1) level=2 ;;
            0) if [ "$level" = 2 ]; then level=1; fi ;;
        esac
        if [ "$level" != 0 ]; then
            export GOW3_GPU_USER_DIR="$gpu_root/runtime" MESA_SHADER_CACHE_DIR="$gpu_root/mesa"
            mkdir -p "$GOW3_GPU_USER_DIR" "$MESA_SHADER_CACHE_DIR"
        fi
        if [ "$level" = 2 ]; then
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
export GOW3_PRESENT_SOCKET="$base/present.sock"
export GOW3_BACKGROUND_WARMUP=0
if [ "$action" = precompile ]; then
    # Offline warm-up uses Turnip serially. The last saved-cache run crashed in
    # V41 while six warm-up workers and the old driver cache were active.
    export GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0
    export GOW3_GPU_COMPILER_WORKERS=1 GOW3_DRIVER_CACHE=1 GOW3_PIPELINE_CACHE=1
    export GOW3_DRIVER_CACHE_LOAD=0
    unset MESA_SHADER_CACHE_DISABLE
    export GOW3_PRECOMPILE_ONLY=1 GOW3_PRECOMPILE_RESULT="$files/diagnostics/pipeline-precompile.result"
    mkdir -p "$files/diagnostics"
    rm -f "$GOW3_PRECOMPILE_RESULT" "$GOW3_PRECOMPILE_RESULT.tmp"
    echo 'GOW2018 offline pipeline compilation: saved pipelines only; guest eboot will not run'
else
    if [ "${level:-0}" = 2 ]; then
        export GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0
    else
        export GOW3_PARALLEL_WARMUP=1
    fi
    echo "GOW2018 pipeline warm-up: parallel=$GOW3_PARALLEL_WARMUP"
fi
export GOW2018_FILTER_ALPHA=1 GOW2018_FILTER_ADD=1
if [ "$(setting gow2018_filter_alpha)" = 0 ]; then export GOW2018_FILTER_ALPHA=0; fi
if [ "$(setting gow2018_filter_add)" = 0 ]; then export GOW2018_FILTER_ADD=0; fi
export GOW2018_BATCH_BUFFERS=1
export GOW3_READBACK_LINEAR=0 GOW3_READBACKS=0 GOW2018_ASYNC_FAULT=0 GOW2018_BALANCED=0
export GOW2018_LIGHT_MASK=1 GOW2018_HDR_PIPELINE=1 GOW2018_PREFETCH=0
if [ "$(setting gow2018_readback_mode)" = 3 ]; then
    export GOW3_READBACKS=1 GOW2018_BALANCED=1 GOW2018_LIGHT_MASK=0 GOW2018_HDR_PIPELINE=0
    export GOW2018_PREFETCH=1 GOW2018_ASYNC_FAULT=1
fi
export GOW2018_CONST1K=0 GOW2018_UPLOAD=0 GOW2018_BATCH4=0 GOW2018_LABELS=0 GOW2018_IB=0 GOW2018_URGENT=0
if [ "$action" = game ] && [ "$GOW2018_BALANCED" = 0 ]; then
    export GOW2018_LABELS=1
fi
export GOW2018_INLINE_CONSTANTS=1 GOW3_DRAW_PIPE=1
affinity_profile=$(setting gow2018_isolation79)
[ -n "$affinity_profile" ] || affinity_profile=1
case "$affinity_profile" in 0|1|2|3|4) ;; *) echo "Invalid GOW2018 affinity profile: $affinity_profile" >&2; exit 2 ;; esac
export GOW3_AFFINITY_PROFILE="$affinity_profile"
case "$affinity_profile" in
  0) affinity_name='R77 automatic reference' ;;
  1) affinity_name='GpuComm 6 / DrawRec 7 / VkRecorder 5' ;;
  2) affinity_name='GpuComm 6 / DrawRec 5 / VkRecorder 7' ;;
  3) affinity_name='GpuComm 6 / DrawRec 4-5 / VkRecorder 7' ;;
  4) affinity_name='GpuComm 6 / DrawRec 7 / VkRecorder 4-5' ;;
esac
echo "GOW2018 thread affinity: profile=$affinity_profile ($affinity_name)"

export GOW3_PIPE_SPIN_US="${GOW3_PIPE_SPIN_US:-5}"
export GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-0}"
export GOW61_TRACE="${GOW61_TRACE:-0}"
export GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-1024}"
[ -r "$runtime/parallel/libgow3gpu.so" ] || { echo 'Missing graphics runtime' >&2; exit 2; }
export LD_LIBRARY_PATH="$runtime/parallel:$LD_LIBRARY_PATH"
echo "GOW2018 readback: mode=$GOW3_READBACKS linearImages=$GOW3_READBACK_LINEAR asyncFault=$GOW2018_ASYNC_FAULT prefetch=$GOW2018_PREFETCH balanced=$GOW2018_BALANCED lightMask=$GOW2018_LIGHT_MASK hdrPipeline=$GOW2018_HDR_PIPELINE"
echo "GOW2018 buffers policy: prefetch=$GOW2018_PREFETCH drawPipe=$GOW3_DRAW_PIPE pipeSpin=${GOW3_PIPE_SPIN_US}us prepWorkers=$GOW3_PREP_WORKERS extraKiB=192 inline=1 renderer=R95-isolated"
echo "GOW2018 CPU memory fault window: ${GOW3_FAULT_WINDOW} KiB (scene-calibrated; override for A/B)"
echo "GOW61 CPU counters: trace=$GOW61_TRACE (set GOW61_TRACE=1 to collect per-draw push/descriptor counts)"
export GOW2018_FILTER_GEOMETRY=1 GOW3_DEFERRED_READBACK=1 GOW2018_WAIT_SITES=1
if [ "$(setting gow2018_filter_geometry)" = 0 ]; then export GOW2018_FILTER_GEOMETRY=0; fi

echo "GOW2018 effects: filterAlpha=$GOW2018_FILTER_ALPHA filterAdd=$GOW2018_FILTER_ADD geometry=$GOW2018_FILTER_GEOMETRY deferred=$GOW3_DEFERRED_READBACK"
case "$turnip" in
 gen8|adreno7xx) use_tu=1 ;;
 custom) case "$custom" in *libvulkan_freedreno*.so|*turnip*.so) use_tu=1 ;; *) use_tu=0 ;; esac ;;
 *) use_tu=0 ;;
esac
export GOW2018_SHADER_TABLES=0
if [ "$use_tu" = 1 ] && [ "$(setting gow2018_depth_fix)" = 1 ]; then
 case ",${TU_DEBUG:-}," in
  *,nolrz,*) ;;
  *) export TU_DEBUG="${TU_DEBUG:+$TU_DEBUG,}nolrz" ;;
 esac
fi
echo "GOW2018 profile: turnip=$use_tu shaderTables=$GOW2018_SHADER_TABLES readbacks=$GOW3_READBACKS TU_DEBUG=${TU_DEBUG:-unset} orderedSplit=0"
# Preserve the validated R42 path even when a stale DMA preference exists.
export GOW3_DIRECT_MEMORY_ACCESS=0 GOW2018_MATERIAL_VRS=0 GOW3_GPU_PROFILE=0
if [ "$action" = game ]; then
    if [ "$(setting gow2018_gpu_timing)" != 0 ]; then export GOW3_GPU_PROFILE=1; fi
fi
echo "GOW2018 GPU tracking: timing=$GOW3_GPU_PROFILE materialVrs=$GOW2018_MATERIAL_VRS dma=$GOW3_DIRECT_MEMORY_ACCESS"
export GOW3_COPY_GPU_BUFFERS=1
unset GOW2018_SPV_DIR
rm -f "$files/diagnostics/r49-shaders/include"
export GOW2018_CAPTURE_DIR="${GOW2018_CAPTURE_DIR:-$files/diagnostics/logs/gpu-capture}"
if [ "$action" = game ] || [ "$action" = precompile ]; then
    unset GOW2018_SCHEDULE57 GOW2018_LAYOUT57
    if [ "${driver_key:-}" = "56166d0d906f9540df2781685a5d73123d921626f573e4b149423773eb9cd974" ] || [ "$profile59" = 1 ]; then
        export GOW2018_SCHEDULE57=1
    fi
    render57=$(setting render_resolution)
    unset GOW2018_TILES58 GOW95_SKY_720
    if [ "${render57:-720p}" = 720p ]; then
        export GOW2018_TILES58=1
        export GOW95_SKY_720=1
    fi
    echo "GOW58 tiles=${GOW2018_TILES58:-0}"
    if [ "${render57:-720p}" = 720p ]; then
        export GOW2018_LAYOUT57=1
    fi
    echo "GOW57 schedule=${GOW2018_SCHEDULE57:-0} layout=${GOW2018_LAYOUT57:-0}"
    # Restore the exact R68-safe expanded pair set; do not add the R69 pairs.
    export GOW2018_EXPAND56=0
    export GOW2018_SELECTIVE_VRS55=0
    if [ "$use_tu" = 1 ] && [ "$(setting gow2018_selective_vrs55)" = 1 ]; then
        export GOW2018_SELECTIVE_VRS55=1
        export GOW2018_EXPAND56=1
    fi
    echo "GOW56 selective=$GOW2018_SELECTIVE_VRS55 expanded=$GOW2018_EXPAND56 lists720=${GOW2018_UBWC54:-0}"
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


echo 'GOW 2018 | Checking Vulkan'
"$probe" --vulkan-only || { echo 'Bionic Vulkan driver initialization failed' >&2; exit 4; }
echo 'GOW 2018 | Linking game modules'
"$runtime/bin/gow3-prepare" "$game" "$out"
echo 'GOW 2018 | Checking eboot and patch locations'
fps=$(setting fps_limit)
resolution=$(setting render_resolution)
low=$(setting gow2018_low)
fog=$(setting gow2018_fog_off)
shadows=$(setting gow2018_shadows)
reflections=$(setting gow2018_reflections)
ssr=$(setting gow2018_ssr)
export GOW92_VISIBILITY=1
if [ "$(setting gow2018_visibility)" = 0 ]; then export GOW92_VISIBILITY=0; fi
# Keep PM4 conditional rendering off independently of the CPU bounds controls.
export GOW3_PREDICATION=0
export GOW94_BOUNDS="$GOW92_VISIBILITY"
if [ "$(setting gow2018_bounds)" = 0 ]; then export GOW94_BOUNDS=0; fi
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
export GOW3_ANDROID_PORT=1 GOW3_UPSCALER=none GOW3_FSR1=0 GOW3_RCAS=0
export GOW3_DMEM_MB=5056 GOW3_VBLANK_HZ=60 GOW3_ENGINE_FPS=60 GOW3_FPS_LIMIT="${fps:-60}"
export GOW2018_IMPORT_LOG=1 GOW3_PRESENT_THREAD=1 GOW3_STALE_READBACK=0 GOW3_FRAME_STATS=1
export GOW3_THREAD_TRACE="${GOW3_THREAD_TRACE:-1}"
echo "GOW2018 CPU thread trace: ${GOW3_THREAD_TRACE} (250 ms /proc sampling; profiler cost logged)"
cd "$base"
echo "Bionic: driver=$turnip chip=$chip; starting God of War (2018)"
# Only retry an incompatible virtual address layout before starting guest code.
attempt=1
while :; do
    status=0
    "$probe" "$out/boot-linked.bin" --content-profile "$out/content.bin" --patches "$out/patches.bin" \
 --app0 "$game" --user "$base/user" --timeout "${GOW3_TIMEOUT:-0}" || status=$?
    if [ "$status" -ne 86 ]; then exit "$status"; fi
    if [ "$attempt" -ge 48 ]; then
        echo 'GOW2018: PRT guard unavailable after 48 layouts' >&2
        exit 86
    fi
    attempt=$((attempt+1))
    echo "GOW2018: PRT guard retry $attempt/48"
done
