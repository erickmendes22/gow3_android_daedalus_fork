#!/system/bin/sh
# Experimental Android/Bionic runtime. No Debian, X server or Linux loader.
set -eu
files=${FXD_FILES:?FXD_FILES must identify the app private files directory}
base="$files/gow3port"
runtime="$base/arm64"
python="$runtime/python/bin/python3.13"
export HOME="$files/home/gow3port" TMPDIR="$base/tmp" XDG_RUNTIME_DIR="$base/tmp"
export PATH=/system/bin
export LD_LIBRARY_PATH="$runtime/lib:$runtime/python/lib"
export PYTHONHOME="$runtime/python" PYTHONPATH="$base/scripts" PYTHONUTF8=1
export GOW3_BIONIC_RUNNER="$base/run-bionic.sh"
export GOW3_CONFIG="$base/gow3.ini"
unset BB_AOT BB_AOT_MISS_LOG
mode=${1:-game}
if [ "$mode" = aot-compile ]; then export GOW3_AOT_COMPILE_ONLY=1; fi
mkdir -p "$TMPDIR" "$HOME" "$base/user" "$base/logs"
# The in-game capture menu writes this trigger. The renderer dumps 6 actual
# consecutive GSR2 VideoOut dispatches (raw scene/depth/motion/output) here.
export GOW3_DUMP_DIR="$base/out/gsr2-capture"
export GOW3_DUMP_TRIGGER="$base/gsr2-capture.trigger"
# Separate one-flip per-draw framebuffer probe, enabled only by the menu action.
export GOW3_GSR2_STAGE_TRIGGER="$base/gsr2-stages.trigger"
export GOW3_DUMP_FRAMES=6
mkdir -p "$GOW3_DUMP_DIR"
[ -f "$GOW3_CONFIG" ] || cp "$base/gow3.default.ini" "$GOW3_CONFIG"
setting() { sed -n "s/^$1=//p" "$GOW3_CONFIG" | tail -n 1; }
chip=$("$runtime/bin/kgsl-chip-id" 2>/dev/null || true)
turnip=${GOW3_BIONIC_DRIVER:-auto}
case "$turnip" in
 auto) case "$chip" in 0x44??????) turnip=gen8 ;; 0x06??????|0x07??????|0x43020[01]00|0x43030b00|0x43050a01|0x43050b00|0x43051401) turnip=adreno7xx ;; *) turnip=system ;; esac ;;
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
 [ -f "$custom" ] || { echo 'Selected custom driver is missing; select a driver on Home' >&2; exit 2; }
 export GOW3_VULKAN_DRIVER="$custom"
 # Companion libraries supplied in the package resolve beside the selected driver.
 export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:${custom%/*}"
else unset GOW3_VULKAN_DRIVER; fi
echo "Bionic Vulkan selection: $turnip${GOW3_VULKAN_DRIVER:+ ($GOW3_VULKAN_DRIVER)}"
export GOW3_ANDROID_INPUT=1 GOW3_PAD_FILE="$base/android-pad.state" GOW3_PAD_QUIET=1
export GOW3_IME_FILE="$base/ime.request" GOW3_AUDIO_FIFO="$base/audio.fifo"
export GOW3_PRESENT_SOCKET="$base/present.sock"
export GOW3_READBACK_LINEAR=1
export GOW3_COPY_GPU_BUFFERS=1
probe="$runtime/bin/gow3-probe"
case ${1:-game} in vulkan) exec "$probe" --vulkan-only ;; esac
out="$base/out"
mkdir -p "$out"
# GOW3_GAME_DIR: the game's folder (eboot.bin, sce_module, sce_sys). Default: gow3port/game.
game=${GOW3_GAME_DIR:-$base/game}
[ -f "$game/eboot.bin" ] || { echo "Game missing: $game (no eboot.bin)" >&2; exit 2; }
echo "Game selection: base=$game update=${GOW3_PATCH_DIR:-none} (update optional)"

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
    # Shared cleanup trap below also removes the ephemeral mods overlay.
fi


# SpartanPort 2.6.0 file mods: resolve the enabled order into a temporary
# read-only game view. The original eboot/game folder is never modified.
mods_view=
mods_on=$(setting load_mods)
case "$mods_on" in 0) ;; *) mods_on=1 ;; esac
if ! mods_view=$("$python" "$base/scripts/mods.py" "$game" --out "$out" \
        --mods-dir "$base/mods" --config "$base/mods.json" --enabled "$mods_on"); then
    echo 'Mods: selected mods could not be mounted; launch cancelled (game files unchanged)' >&2
    exit 2
fi
case "$mods_view" in
    "$out"/mod-game-*) game=$mods_view ;;
    *) [ -f "$mods_view/eboot.bin" ] || { echo "Mods: invalid game view $mods_view" >&2; exit 2; }
       game=$mods_view ;;
esac
trap '
    case "${mods_view:-}" in "$out"/mod-game-*) rm -rf -- "$mods_view" ;; esac
    if [ -n "${update_view:-}" ]; then "$python" "$base/scripts/game_update.py" remove "$update_view" 2>/dev/null || true; fi
' EXIT
echo "Mods: load_mods=$mods_on game_view=$game"
# CPU-only verification must not load Vulkan, media, or the game runtime.
# A loader failure is not evidence of an unsupported ARM64 CPU.
host_status=0
"$runtime/bin/gow3-aot-host-check" --aot-host-check || host_status=$?
case "$host_status" in
    0) ;;
    6) echo 'AOT: CPU does not meet the ARMv8.2 profile.' >&2; exit 6 ;;
    *) echo "AOT: independent ARM64 host check could not run (exit=$host_status); see linker/error above." >&2; exit 5 ;;
esac
vulkan_status=ok
if [ "$mode" != aot-compile ]; then
    "$probe" --vulkan-only || { result=$?; echo "Bionic renderer/driver initialization failed (exit=$result); CPU check already passed." >&2; exit 4; }
fi
"$python" "$base/scripts/aot_local.py" --prepare "$runtime/bin/gow3-prepare" --game "$game" --out "$out" || exit 5
# Graphics options, patch selection and the direct memory (DMEM)/VBlank the selected patches need.
# GOW3_DEVICE_MEM_MB lets launch_env.py gate the patches by the device's RAM (insufficient-memory-budget).
mem_kb=$(awk '/^MemTotal:/{print $2}' /proc/meminfo 2>/dev/null || true)
[ -n "$mem_kb" ] && [ "$mem_kb" -gt 0 ] && export GOW3_DEVICE_MEM_MB=${GOW3_DEVICE_MEM_MB:-$((mem_kb/1024))}
# Select game rendering resolution directly.
export GOW3_ANDROID_PORT=1
# R7 forensic probe: one 32x18 RGB readback per GSR2 Vulkan stage, written
# into android-game.log. No image substitution and no framegen/HUD changes.
# No recurring GPU forensic probe in the stable spatial-only mode.
export GOW3_GSR2_AUTO_PROBE=0
# Experimental R8 correctness: initialize every GSR2 display tile before native UI.
export GOW3_GSR2_PREFILL_DISPLAY=1
# Upstream in-process bloodframe is opt-in; settings can update this file live.
export GOW3_LSFG_STATE_FILE="$base/framegen.state"
export GOW3_LSFG_LIB="$runtime/lib/libbloodframe.so"
export GOW3_LSFG_DLL="$base/Lossless.dll"
export GOW3_GAME_DIR="$game"
# Save dialogs temporarily switch the Android overlay to D-pad/Cross/Circle.
export GOW3_SAVE_DIALOG_ACTIVE_FILE="$base/save-dialog.active"
rm -f "$GOW3_SAVE_DIALOG_ACTIVE_FILE"
unset GOW3_ANDROID_FSR_FIXED_OUTPUT GOW3_RENDER_RES GOW3_PATCH_INPUT_RES
export GOW3_UPSCALER=none
export GOW3_FSR1=0
export GOW3_RCAS=0
launch_env=$("$python" "$base/scripts/launch_env.py" --game "$game" --config "$GOW3_CONFIG" \
    --state "$out/graphics_state.json" --regional-out "$out" \
    --patches-dir "${GOW3_PATCHES_DIR:-$base/patches}" \
    --patches-config "${GOW3_PATCHES_CONFIG:-$base/patches.json}" --shell)
eval "$launch_env"
echo "FPS policy: selected=${GOW3_FPS_TARGET:-unknown} engine=${GOW3_ENGINE_FPS:-unknown} virtual_vblank=${GOW3_VBLANK_HZ:-unknown} videoout_limit=${GOW3_FPS_LIMIT:-unknown} display=${GOW3_DISPLAY_HZ:-unknown}Hz"
cp "$out/patch_status.json" "$base/logs/patch_status.json"
# Compile on the launcher; the game path may only use validated native cache.
compiler="$runtime/aot/bin/libbbrecomp.so"
[ -x "$compiler" ] || { echo 'AOT: Android compiler unavailable' >&2; exit 5; }
cache_only=
if [ "$mode" != aot-compile ]; then cache_only=--require-cache; fi
aot=$(exec "$python" "$base/scripts/aot_local.py" --android --game "$game" \
    --boot "$out/boot-linked.bin" --patches "$out/patches.bin" \
    --out "$files/gow3-aot" --compiler "$compiler" --bundle "$runtime/aot/bundle" $cache_only) || {
    result=$?
    if [ "$result" = 7 ]; then exit 7; fi
    exit 5
}
echo 'AOT: local ARM64 code ready'
if [ "$mode" = aot-compile ]; then exit 0; fi
export BB_AOT="$aot/libgow3aot.so" BB_AOT_MISS_LOG="$base/logs/aot-misses.log"
# All selected Mali drivers use identical proof-based optimizations.
export GOW3_MALI_SHADER_EXACT=${GOW3_MALI_SHADER_EXACT:-1}
export GOW3_MALI_MATRIX_EXACT=${GOW3_MALI_MATRIX_EXACT:-1}
export GOW3_MALI_PUSH_TEMPLATES=${GOW3_MALI_PUSH_TEMPLATES:-1}
export GOW3_MALI_DISJOINT_STORE=${GOW3_MALI_DISJOINT_STORE:-1}
# Do not force the desktop 1080p GSR2 output when the verified game patch uses
# another native target: the temporal targets must match the actual guest frame.
if [ "${GOW3_UPSCALER:-none}" = gsr2 ]; then
    # Temporary user-requested fallback: Qualcomm's current-frame spatial
    # reconstruction only. Never reuse previous frame, never add Halton
    # jitter, and NEVER substitute a forced 720p source/output.
    # The game uses the resolution actually selected in Graphics settings.
    export GOW3_GSR2_SPATIAL_ONLY=1
    export GOW3_GSR2_DIRECT_VIDEOOUT=1
    export GOW3_GSR2_PREHUD_COMPOSITE=0
    unset GOW3_GSR2_INPUT_RES GOW3_GSR2_OUTPUT_RES GOW3_OUTPUT_RES
    echo "GSR2: spatial-only reset=1 jitter=0 input/output=real-guest-videoout"
else
    unset GOW3_GSR2_SPATIAL_ONLY GOW3_GSR2_DIRECT_VIDEOOUT
    unset GOW3_GSR2_PREHUD_COMPOSITE GOW3_OUTPUT_RES
fi
# Mali PanVK safe profile. Do not change Snapdragon, Exynos system Vulkan or
# imported drivers that are not Panfrost. Opt out with GOW3_MALI_SAFE_MODE=0.
case "${GOW3_VULKAN_DRIVER:-}" in
  */libvulkan_panfrost.so)
    if [ "${GOW3_MALI_SAFE_MODE:-1}" != 0 ]; then
      # PanVK's Vulkan AHB import succeeds on G615/G720, but direct GPU
      # presentation can leave a black Android surface. Read the completed
      # game frame into a host buffer and copy into a linear, CPU-writable AHB.
      # Off (0) reverts to the unmodified accelerated path for comparisons.
      export GOW3_MALI_CPU_PRESENT=${GOW3_MALI_CPU_PRESENT:-1}
      # Do not wait for each GPU->CPU fence on the PM4/presentation producer:
      # a worker reads completed per-frame buffers and delivers AHB frames.
      # =0 retains the synchronous CPU presentation behavior.
      export GOW3_MALI_ASYNC_PRESENT=${GOW3_MALI_ASYNC_PRESENT:-1}
      export GOW3_MALI_BLOODFRAME=${GOW3_MALI_BLOODFRAME:-1}
      export GOW3_MALI_DMA_READ_PRECISE=${GOW3_MALI_DMA_READ_PRECISE:-1}
      export GOW3_MALI_DMA_DEFERRED=${GOW3_MALI_DMA_DEFERRED:-1}
      # Exact PanVK V3 Mali CSF defaults from Bachata 0.2.5.
      # The Kbase driver itself implements these, not the GoW3 Vulkan backend.
      # R5 still returns VK_ERROR_DEVICE_LOST after readback wait elimination.
      # Test the original driver synchronization path rather than GPU-side CSF
      # semaphore waits. This is a conservative A/B choice, not a proven cause.
      export PANVK_KBASE_GPU_SEMAPHORE_WAITS=${PANVK_KBASE_GPU_SEMAPHORE_WAITS:-0}
      export GOW3_MALI_UNLOCKED_SUBMIT_THROTTLE=${GOW3_MALI_UNLOCKED_SUBMIT_THROTTLE:-1}
      echo "Mali submit safety: gpu_waits=$PANVK_KBASE_GPU_SEMAPHORE_WAITS unlocked_throttle=$GOW3_MALI_UNLOCKED_SUBMIT_THROTTLE"
      # Recycle tiler chunks on GPU via FINISH_FRAGMENT/FRAGMENT_COMPLETED;
      # =1 uses the older queue-draining heap-renewal fallback.
      export PANVK_KBASE_SKIP_HEAP_OPS=${PANVK_KBASE_SKIP_HEAP_OPS:-0}
      # On Mali G720/v12 the driver chooses EARLY_ZS_INTERSECT where valid;
      # =1 forces full preload, which needlessly reads some depth tiles.
      export PANVK_ZS_PRELOAD_ALWAYS=${PANVK_ZS_PRELOAD_ALWAYS:-0}
      # 1080p H.264 YUV420P cinematic decoder: pack directly into the
      # game's NV12 framebuffer instead of allocating an FFmpeg NV12 frame,
      # sws_scale() converting, then memcpy() copying the full picture.
      # Only exact 8bit 4:2:0/even frames take this path. =0 restores swscale.
      export GOW3_VIDEODEC_NV12_DIRECT=${GOW3_VIDEODEC_NV12_DIRECT:-1}
      # AHB transaction geometry in gow3present.c already scales the buffer
      # to the physical SurfaceView. No need to CPU-upscale a verified 540p
      # guest frame to the app's historical 1280x720 AHB. Leave higher
      # resolutions and unverified eboots at their original 1280x720.
      # GOW3_MALI_NATIVE_AHB=0 restores the previous output size.
      export GOW3_MALI_NATIVE_AHB=${GOW3_MALI_NATIVE_AHB:-1}
      unset GOW3_MALI_PRESENT_NATIVE_EXTENT
      if [ "$GOW3_MALI_CPU_PRESENT" = 1 ] &&
         [ "$GOW3_MALI_NATIVE_AHB" = 1 ] &&
         [ "${GOW3_RESOLUTION_STATUS:-}" = verified-direct-game-patch ]; then
        case "${GOW3_PATCH_INPUT_RES:-}" in
          960x540|854x480|752x424|640x360|426x240)
            export GOW3_SCREEN_W="${GOW3_PATCH_INPUT_RES%x*}"
            export GOW3_SCREEN_H="${GOW3_PATCH_INPUT_RES#*x}"
            export GOW3_MALI_PRESENT_NATIVE_EXTENT=1
            ;;
        esac
      elif [ "$GOW3_MALI_CPU_PRESENT" = 1 ] &&
           [ "$GOW3_MALI_NATIVE_AHB" = 1 ] &&
           [ "${GOW3_RESOLUTION_STATUS:-}" = native-game-patch ] &&
           { [ "${GOW3_PATCH_STATUS:-}" = validated ] ||
             [ "${GOW3_PATCH_STATUS:-}" = partial-signature-discovery ]; } &&
           [ "${GOW3_GAME_VERSION:-}" = 01.02 ] &&
           [ "${GOW3_EBOOT_SHA256:-}" = 6e72330e9092e5164049b865e5568f2d450904001a73fe0a2f4b39194c195b3c ]; then
        # The canonical 480p PS4 patch has no GOW3_PATCH_INPUT_RES by
        # design. Its verified 854x480 VideoOut must not be CPU-upscaled
        # into the historical 1280x720 AHB (R16 log 203435).
        case ";${GOW3_PATCHES:-};" in
          *";Resolution Patch - 480p;"*)
            export GOW3_SCREEN_W=854 GOW3_SCREEN_H=480
            export GOW3_MALI_PRESENT_NATIVE_EXTENT=1
            ;;
        esac
      fi
      # 4 buffers rather than 3 gives the FIFO compositor one spare release
      # while the CPU prepares the next image. GOW3_PRESENT_BUFFERS=3 restores
      # the old setting; keep the user's VSync preference untouched.
      export GOW3_PRESENT_BUFFERS=${GOW3_PRESENT_BUFFERS:-4}
      # Fuse alpha normalization with copying RGBA using ARM64 NEON.
      # Set 0 to compare against the previous memcpy + alpha pass.
      export GOW3_MALI_AHB_FAST_COPY=${GOW3_MALI_AHB_FAST_COPY:-1}
      # Use the verified guest patch size as the CPU-present intermediate
      # while preserving the full Android AHB resolution. 0 restores the
      # previous 1920x1080 source for a controlled compatibility comparison.
      export GOW3_MALI_PRESENT_REDUCE=${GOW3_MALI_PRESENT_REDUCE:-1}
      # Under normal pressure evict clean/stale textures first; postpone
      # costly synchronous dirty-image writebacks until ~90% of the Mali
      # memory budget (critical GC still evicts safely at ~95%).
      export GOW3_MALI_GC_CLEAN_FIRST=${GOW3_MALI_GC_CLEAN_FIRST:-1}
      # Restore stable 85% pressure threshold. 88% was unproven for steady
      # 5 FPS and risks retaining extra memory on a memory-shared GPU.
      # Critical cleanup remains at 95%, and =88 is still available.
      export GOW3_MALI_GC_PRESSURE_PCT=${GOW3_MALI_GC_PRESSURE_PCT:-87}
      # G720 2026-11-06 runtime: GC trigger=70% while usage was only
      # ~78% of budget and below 85% pressure. This caused 701 *routine*
      # image evictions in 24 reports, with zero dirty downloads.
      # Stop evicting healthy reusable images with no memory pressure.
      # =70 reproduces the logged baseline for tester A/B.
      # Pressure remains 85% and critical reclaim remains 95%.
      export GOW3_MALI_GC_TRIGGER_PCT=${GOW3_MALI_GC_TRIGGER_PCT:-87}
      if [ "${GOW3_DEVICE_MEM_MB:-0}" -gt 0 ] && [ "${GOW3_DEVICE_MEM_MB:-0}" -le 9216 ]; then
          export GOW3_ANDROID_8GB_MEMORY=${GOW3_ANDROID_8GB_MEMORY:-1}
      fi
      if [ "${GOW3_ANDROID_8GB_MEMORY:-0}" = 1 ]; then
          export GOW3_MALI_VMA_BLOCK_MIB=${GOW3_MALI_VMA_BLOCK_MIB:-64}
          echo "GOW3_MALI_MEMORY_POLICY low_memory=1 physical_mib=$GOW3_DEVICE_MEM_MB staging_keep_mib=${GOW3_STAGING_KEEP_MB:-32}"
      fi
      # The source-project 68 vs 53 FPS worker result is NOT a G615/G720
      # measurement. Their 2026-11-04 device logs used zero preparation
      # workers. Restore this known Mali baseline and avoid competing with
      # the game's FEX thread until identical-scene A/B proves otherwise.
      # =4 explicitly opts back into checksummed background preparation.
      export GOW3_PREP_WORKERS=${GOW3_PREP_WORKERS:-0}
      # Fixed-L1 FEX hot-code lookup can miss repeatedly in a large game.
      # The upstream/pinned FEX default disables its L2 JIT lookup to save
      # RAM, trading for more repeated lookup/compilation stutters. Retain
      # compiled blocks in L2 on Mali only; no change to guest TSO semantics.
      # =0 restores the previous cache behavior for a controlled A/B.
      export GOW3_FEX_L2_CACHE=${GOW3_FEX_L2_CACHE:-1}
      # Same God of War III on Bachata glibc/PanVK: FEX performance profile
      # multiblock=1, maxInst=10000; pinned FEX defaults 1/5000.
      # Match only the code-block policy on Mali; do NOT copy Bachata's
      # smc=none because disabling self-modifying-code checks can break games.
      # 0/5000 independently restore the upstream FEX policy for A/B.
      export GOW3_FEX_MULTIBLOCK=${GOW3_FEX_MULTIBLOCK:-1}
      export GOW3_FEX_MAX_INST=${GOW3_FEX_MAX_INST:-10000}
      # PM4 coroutine spin fix: when the only guest submit is waiting for a
      # memory label and there is no command ready, let the FEX producer run.
      # Same-CPU native benchmark: 71ms -> 40ms useful-work completion,
      # 35.9ms -> 4.9ms CPU waste. This is tester-only, NOT proven FPS.
      # Set 0 to restore original busy-spin behavior.
      export GOW3_MALI_PM4_IDLE_BACKOFF_US=${GOW3_MALI_PM4_IDLE_BACKOFF_US:-20}
      # Sleep only one out of eight blocked PM4 resumes. Set =1 for original.
      export GOW3_MALI_PM4_YIELD_BATCH=${GOW3_MALI_PM4_YIELD_BATCH:-8}
      # No checksum consumer when prep_workers=0; set =1 for the old path.
      export GOW3_PM4_CHECKSUM_ALWAYS=${GOW3_PM4_CHECKSUM_ALWAYS:-0}
      # Dirty bitsets only feed the optional two-stage draw recorder.
      # With direct Vulkan draws, tracking them is unused CPU work.
      # =1 restores old tracking independently of draw workers.
      export GOW3_PM4_DIRTY_ALWAYS=${GOW3_PM4_DIRTY_ALWAYS:-0}
      # The TextureSet memo only accepted precomputed hashes; Android
      # had disabled prep workers, leaving that path inactive on misses.
      # Compute equivalent hashes on the GPU thread only when a worker
      # has not produced them, and still validate generation/backing.
      # =0 disables inline fallbacks without disabling existing worker prep.
      export GOW3_MALI_INLINE_TEXTURE_SETS=${GOW3_MALI_INLINE_TEXTURE_SETS:-1}
      # Reuse only retired identical VkImages after GPU completion; cap 128 MiB
      # and purge before pressure (90% budget). 0 restores vmaCreateImage each time.
      # Mali G720: PanVK forbids AFBC whenever COLOR images declare
      # VK_IMAGE_USAGE_STORAGE_BIT. Render-only 2D 32bpp images now omit
      # unnecessary STORAGE usage; any guest imageStore safely promotes its
      # backing with a copy. =0 restores the previous all-STORAGE behavior.
      # Uniform guest shader constants: enabled by default for both VS/FS.
      # The Vulkan runtime automatically rejects this path if PanVK lacks
      # uniformBufferStandardLayout or needs more than 256-byte UBO alignment.
      # =0 restores previous SSBO lowering, =1 selects VS-only.
      export GOW3_UBO=${GOW3_UBO:-2}
      export GOW3_MALI_AFBC_COLOR_RT=${GOW3_MALI_AFBC_COLOR_RT:-1}
      export GOW3_MALI_BC_IMAGE_POOL=${GOW3_MALI_BC_IMAGE_POOL:-1}
      # Native ETC2 is automatically preferred for compatible BC1/BC3
      # textures on PanVK. No user-facing performance switch or INI flag:
      # the runtime selects ETC2 only if Vulkan advertises all required
      # features and the texture is sampled-only. Preserve a hidden
      # developer rollback for troubleshooting an unexpected driver regression.
      export GOW3_MALI_BCN_TO_ETC2=${GOW3_MALI_BCN_TO_ETC2:-1}
       # Separately recycle completed exact-match R32G32B32A32Uint images:
       # 64 MiB/24 entries, independent of the existing BC pool.
       # G720 20261106-192404: 12 RGBA128 exact-image reuses / 320
       # requests, no VMA budget-pressure purge or OOM. Low hit ratio does
       # NOT mean a hit has low value when individual cold allocations
       # reach 780 ms. Do not discard those verified wins without matched
       # pressure/FPS evidence. The 90%-budget guard still releases idle
       # images under real pressure. =0 explicitly disables this pool.
       export GOW3_MALI_RGBA128_IMAGE_POOL=${GOW3_MALI_RGBA128_IMAGE_POOL:-1}
      export GOW3_MALI_TRANSIENT_IMAGE_POOL=${GOW3_MALI_TRANSIENT_IMAGE_POOL:-1}
      export GOW3_MALI_TRANSIENT_REBIND_LAST=${GOW3_MALI_TRANSIENT_REBIND_LAST:-0}
      # Memory-only recycling: on an exact VkImage miss, a completed
      # non-dedicated VMA suballocation may be rebound to a DIFFERENT new
      # VkImage after Vulkan size/alignment/type/dedicated guards. Never
      # reuse the old VkImage, its layout, image view or GPU pixels.
      # Hardware benefit is not measured yet: default remains 0.
      # =1 enables the independently rollbackable PanVK experiment.
      export GOW3_MALI_REBIND_RETIRED_MEMORY=${GOW3_MALI_REBIND_RETIRED_MEMORY:-0}
      # Experimental G720 cold-scene retention: BC 128->192 MiB / 24->48 images,
      # RGBA128 64->96 MiB / 24->48; only *retired exact-matched* VkImages.
      # Actual VMA device-local 90% budget guard still flushes on pressure.
      # Set =0 to restore original quota. Do not override the RGB/BC alias guard.
      export GOW3_MALI_SCENE_IMAGE_RETENTION=${GOW3_MALI_SCENE_IMAGE_RETENTION:-1}
      # Retire only clean, unbound BC<->RGBA aliases when their GPU tick has
      # actually completed; always preserve the layout/format reuse guard.
      # =0 restores the 32-tick lifetime without early retirement.
      export GOW3_MALI_BC_ALIAS_RETIRE=${GOW3_MALI_BC_ALIAS_RETIRE:-2}
      # 2010842: FindImage's access tick is not a record of all later Vulkan
      # image/view uses (including refresh, copy and deferred recording).
      # Keep logical alias eviction and exact pools, but never return a live
      # handle to a pool based solely on an earlier lookup tick. The native
      # DeleteImage fallback defers physical release to the scheduler timeline.
      # No new GPU wait; this is the conservative resource lifetime policy.
      export GOW3_MALI_EAGER_COMPLETED_RETIRE=0
      # G720 logs isolate repeated 88-232 ms vkAllocateMemory stalls when VMA
      # requests 128/256 MiB. Prefer 32 MiB for ordinary heap blocks, retaining
      # VMA budget/dedicated-allocation checks; set =0 for the original policy.
      export GOW3_MALI_VMA_BLOCK_MIB=${GOW3_MALI_VMA_BLOCK_MIB:-128}
      # Lightweight stage timings ON by default for PanVK CPU-present.
      # Samples one frame in 32, logs one aggregate per ~5 s, no captures.
      # Set 0 to measure baseline without the counters.
      # Opaque, side-effect-free fragment programs can reject occluded pixels
      # before expensive shading on Mali. Reuses the existing shader cache.
      # 0 restores unchanged SPIR-V modules without touching cache data.
      export GOW3_MALI_SHADER_EXACT=${GOW3_MALI_SHADER_EXACT:-1}
      export GOW3_MALI_MATRIX_EXACT=${GOW3_MALI_MATRIX_EXACT:-1}
      export GOW3_MALI_PUSH_TEMPLATES=${GOW3_MALI_PUSH_TEMPLATES:-1}
      export GOW3_MALI_GPU_EARLY_Z=${GOW3_MALI_GPU_EARLY_Z:-1}
      # PanVK lacks push descriptors on some variants. The copy shader can
      # now use GPU-tick-safe descriptor sets instead of ~1024 transfer regions.
      # 0 restores the original vkCmdCopyBuffer path.
      export GOW3_MALI_MULTI_COPY_PANVK=${GOW3_MALI_MULTI_COPY_PANVK:-1}
      export GOW3_MALI_PERF_STATS=${GOW3_MALI_PERF_STATS:-1}
      # Lightweight five-second per-frame workload and GPU-thread wait statistics.
      export GOW3_FRAME_STATS=${GOW3_FRAME_STATS:-1}
      # Count actual guest file reads for Pos050 independently of WAD_STATS allocations.
      export GOW3_MALI_WAD_IO=${GOW3_MALI_WAD_IO:-1}
      # G720 matched driver/960x540: the 2-worker + deep-queue experiment
      # ran ~5 FPS vs ~6 FPS with the old 1-worker/2-submit baseline.
      # This is a paired configuration regression, not a proof that the
      # compiler worker alone caused it. Keep the known baseline; =2 opt in.
      export GOW3_GPU_COMPILER_WORKERS=${GOW3_GPU_COMPILER_WORKERS:-1}
      # Async worker-wait remains opt-in. G720's established warm-cache
      # baseline compiles first-use graphics synchronously on the GPU thread;
      # =1 enables worker compile with strict no-skipped-draw waiting.
      export GOW3_MALI_ASYNC_DRAW_WAIT=${GOW3_MALI_ASYNC_DRAW_WAIT:-0}
      export GOW3_BACKGROUND_WARMUP=${GOW3_BACKGROUND_WARMUP:-1}
      export GOW3_MALI_PREPARE_CACHED_PIPELINES=${GOW3_MALI_PREPARE_CACHED_PIPELINES:-1}
      # Match Beta 3's bounded submission window. Host copies, Vulkan
      # timeline waits and the separate guest-frame limit retain their order.
      export GOW3_VK_MAX_IN_FLIGHT=${GOW3_VK_MAX_IN_FLIGHT:-8}
      # Bachata-style pending GPU tick cache; set 0 for old polling behavior.
      export GOW3_MALI_CACHED_PENDING_TICKS=${GOW3_MALI_CACHED_PENDING_TICKS:-1}
      # Avoid a global buffer barrier on unrelated image layout transitions.
      # Buffer tracking survives until RAW/WAR/WAW or the next queue submit.
      # =0 reverts to the previously verified all-in-one barrier path.
      export GOW3_MALI_IMAGE_BARRIER_SPLIT=${GOW3_MALI_IMAGE_BARRIER_SPLIT:-1}
      # Scoped VkBufferMemoryBarrier2 uses the full tracked read/write set;
      # >8 ranges, invalid ranges and submissions retain the original global
      # barrier. A/B =0 restores it, without changing image-layout ordering.
      export GOW3_MALI_LOCAL_BUFFER_BARRIERS=${GOW3_MALI_LOCAL_BUFFER_BARRIERS:-1}
      # Read-after-read same-layout images require no Vulkan barrier.  Preserve
      # all read stage/access scopes and merge contiguous identical image
      # subresource barriers. =0 restores the original barrier path.
      export GOW3_MALI_IMAGE_RAR_ELIDE=${GOW3_MALI_IMAGE_RAR_ELIDE:-1}
      # GPU-tick priority: use actual semaphore completion and exact read stages.
      export GOW3_MALI_DIRECT_TIMELINE_WAIT=${GOW3_MALI_DIRECT_TIMELINE_WAIT:-1}
      export GOW3_MALI_GPU_TICK_PROFILE=${GOW3_MALI_GPU_TICK_PROFILE:-1}
      export GOW3_MALI_SHADER_STAGE_BARRIERS=${GOW3_MALI_SHADER_STAGE_BARRIERS:-1}
      export GOW3_MALI_MERGE_LOAD_PASSES=${GOW3_MALI_MERGE_LOAD_PASSES:-1}
      # Keep the previous freeze-safe queue bound. Helper and transcode
      # prewarm are independently reversible; use existing guarded paths.
      export GOW3_TEXTURE_HELPER=${GOW3_TEXTURE_HELPER:-0}
      export GOW3_MALI_PREWARM_TRANSCODE=${GOW3_MALI_PREWARM_TRANSCODE:-1}
      echo "Mali GPU tick priority: direct=$GOW3_MALI_DIRECT_TIMELINE_WAIT profile=$GOW3_MALI_GPU_TICK_PROFILE exact_stages=$GOW3_MALI_SHADER_STAGE_BARRIERS merge_load=$GOW3_MALI_MERGE_LOAD_PASSES tex_helper=$GOW3_TEXTURE_HELPER prewarm_transcode=$GOW3_MALI_PREWARM_TRANSCODE"
      export GOW3_VIDEOOUT_LABEL_RETIRE=1
      # Bachata S4 completes Present() before publishing a guest flip event.
      # Do not acknowledge a Mali guest framebuffer while swap work is queued
      # on a different thread; this could recycle a not-yet-presented image.
      export GOW3_PRESENT_THREAD=0
      # Beta 3 prepares two guest frames by default. Honor the user's queue
      # setting and retain the separate Vulkan in-flight submission bound.
      mali_frames_ahead=$(setting frames_queued)
      case "$mali_frames_ahead" in
        0|1|2) ;;
        *) mali_frames_ahead=2 ;;
      esac
      export GOW3_FRAMES_AHEAD=${GOW3_FRAMES_AHEAD:-$mali_frames_ahead}
      # Honor the persisted readback choice. Beta 3 lets CPU reads use the
      # last published copy while deferred writes still wait on the GPU.
      export GOW3_DEFERRED_READBACK=${GOW3_DEFERRED_READBACK:-1}
      export GOW3_STALE_READBACK=${GOW3_STALE_READBACK:-1}
      export GOW3_MALI_COALESCE_DOWNLOADS=${GOW3_MALI_COALESCE_DOWNLOADS:-1}
      export GOW3_MALI_STAGING_PRESSURE_RECLAIM=${GOW3_MALI_STAGING_PRESSURE_RECLAIM:-1}
      echo "Mali Beta3 ports: coalesce_downloads=$GOW3_MALI_COALESCE_DOWNLOADS staging_pressure_reclaim=$GOW3_MALI_STAGING_PRESSURE_RECLAIM"
      export GOW3_MALI_EARLY_READBACK_SUBMIT=${GOW3_MALI_EARLY_READBACK_SUBMIT:-1}
      export GOW3_MALI_COALESCE_EOP_READBACK=${GOW3_MALI_COALESCE_EOP_READBACK:-1}
      export GOW3_MALI_NATIVE_DRAW_BATCH=${GOW3_MALI_NATIVE_DRAW_BATCH:-1}
      export GOW3_MALI_SUBMIT_HISTORY=${GOW3_MALI_SUBMIT_HISTORY:-1}
      export GOW3_MALI_TINY_PRODUCER_PREFETCH=${GOW3_MALI_TINY_PRODUCER_PREFETCH:-1}
      export GOW3_MALI_TINY_READBACK_FIRST=${GOW3_MALI_TINY_READBACK_FIRST:-1}
      export GOW3_MALI_READBACK_VERSION_DEDUP=${GOW3_MALI_READBACK_VERSION_DEDUP:-1}
      export GOW3_MALI_UPLOAD_STRIPES=${GOW3_MALI_UPLOAD_STRIPES:-1}
      # Small resolved, read-only stream copies no longer queue recorder work.
      # Explicit 0 restores the R17 path if a device regresses.
      export GOW3_MALI_INLINE_RESOLVED_SMALL_COPY=${GOW3_MALI_INLINE_RESOLVED_SMALL_COPY:-1}
      echo "Mali R18: inline_resolved_copy=$GOW3_MALI_INLINE_RESOLVED_SMALL_COPY submit_history=$GOW3_MALI_SUBMIT_HISTORY tiny_first=$GOW3_MALI_TINY_READBACK_FIRST version_dedup=$GOW3_MALI_READBACK_VERSION_DEDUP upload_stripes=$GOW3_MALI_UPLOAD_STRIPES producer_prefetch=$GOW3_MALI_TINY_PRODUCER_PREFETCH"
      echo "Mali R9: native_draw_batch=$GOW3_MALI_NATIVE_DRAW_BATCH coalesce_eop=$GOW3_MALI_COALESCE_EOP_READBACK"
      export GOW3_MALI_TEXTURE_BATCH_MIB=${GOW3_MALI_TEXTURE_BATCH_MIB:-16}
      # Copy only the prefix needed by changed linear color mips. Keep image
      # offsets and use the full path for tiled, converted or depth images.
      export GOW3_MALI_PARTIAL_LINEAR_UPLOAD=${GOW3_MALI_PARTIAL_LINEAR_UPLOAD:-2}
      echo "Mali texture-cache safety: early_readback_submit=$GOW3_MALI_EARLY_READBACK_SUBMIT texture_batch_mib=$GOW3_MALI_TEXTURE_BATCH_MIB exact_pool_only=$([ "$GOW3_MALI_REBIND_RETIRED_MEMORY" = 0 ] && echo yes || echo no)"
      export GOW3_MALI_CANONICAL_INDEX_BIND=${GOW3_MALI_CANONICAL_INDEX_BIND:-1}
      export GOW3_MALI_PROTECT_HOT_IMAGE_SHAPES=${GOW3_MALI_PROTECT_HOT_IMAGE_SHAPES:-1}
      # The GoW3-specific partial-height cache shortcut is not in the
      # Bachata renderer. It may alias an earlier target after a layout or
      # sample-count change. Prefer correct full image reconstruction on Mali.
      export GOW3_PARTIAL_HEIGHT_VIEWS=0
      # Pass captures force GPU render-pass breaks and extra readbacks. They are
      # for a controlled diagnostic session, never for ordinary Mali gameplay.
      # Explicit GOW3_MALI_AUTOCAPTURE=1 is still available to the developer.
      # Gameplay now defaults to no forensic capture or trace; explicit flags
      # still enable diagnostics without changing the proven render path.
      export GOW3_MALI_VISUAL_TRACE=${GOW3_MALI_VISUAL_TRACE:-0}
      # Full GPU attachment copies can induce PanVK device loss (G720).
      # CPU/AHB snapshots and image/draw telemetry are also opt-in.
      export GOW3_MALI_AUTOCAPTURE=${GOW3_MALI_AUTOCAPTURE:-0}
      export GOW3_MALI_CPU_SNAPSHOTS=${GOW3_MALI_CPU_SNAPSHOTS:-0}
      export GOW3_MALI_PRESENT_PROBE=${GOW3_MALI_PRESENT_PROBE:-0}
      export GOW3_MALI_PRESENT_TRACE=${GOW3_MALI_PRESENT_TRACE:-0}
      if [ "$GOW3_MALI_AUTOCAPTURE" = 1 ] || [ "$GOW3_MALI_CPU_SNAPSHOTS" = 1 ]; then
        export GOW3_MALI_CAPTURE_DIR="$base/logs/mali-captures"
        export GOW3_CAPTURE_DIR="$GOW3_MALI_CAPTURE_DIR"
        mkdir -p "$GOW3_MALI_CAPTURE_DIR"
        rm -f "$GOW3_MALI_CAPTURE_DIR"/guest_*.bmp "$GOW3_MALI_CAPTURE_DIR"/post_*.bmp \
              "$GOW3_MALI_CAPTURE_DIR"/cpu_*.bmp "$GOW3_MALI_CAPTURE_DIR"/frame_*.txt \
              "$GOW3_MALI_CAPTURE_DIR"/scene_*.bmp "$GOW3_MALI_CAPTURE_DIR"/scene_*_pass.txt \
               "$GOW3_MALI_CAPTURE_DIR"/ahb_*.bmp
        # Grouped printf never asks Android mksh to create a heredoc temp file.
        # Android's default heredoc spool under /data/local is not writable.
        {
          printf '%s\n' 'PanVK stages: GPU image-create -> view-create/reject -> texture-binding -> draw -> VideoOut -> guest/post/cpu -> AHB -> Android IPC.'
          printf '%s\n' 'GOW3_MALI_VISUAL records sampled events keyed by image UID, shader hash, flip and AHB buffer; summaries are cumulative, not proof of pixel correctness.'
          printf '%s\n' 'scene_????_3d_colorN.bmp = REAL Vulkan render-target contents after selected 3D draws.'
          printf '%s\n' 'scene_????_3d_depth.bmp = REAL Vulkan depth attachment, grayscale; scene_????_color is first non-depth pass.'
          printf '%s\n' 'scene_????_3d_stencil.bmp = stencil aspect as grayscale where available.'
          printf '%s\n' 'scene_*_pass.txt = pass shader hashes, buffer addresses, physical formats and skip/failure reasons.'
          printf '%s\n' 'ahb_*.bmp = final CPU-writable AHardwareBuffer after scaling/letterboxing and alpha normalization.'
          printf '%s\n' 'frame_*.txt = scene passes, depth, samples and shader hashes; not a scene screenshot.'
          printf '%s\n' 'Previews: accepted guest frames 1 4 12 32 120 360 480 720 and first nonblack transition.'
          printf '%s\n' 'Previews at most 960x540 BMP; stage metadata and MALI_VIDEOOUT_SKIP recorded in android-game.log.'
        } > "$GOW3_MALI_CAPTURE_DIR/README.txt"
      fi
      echo "PanVK Mali safety: compile=$GOW3_GPU_COMPILER_WORKERS async_worker_wait=$GOW3_MALI_ASYNC_DRAW_WAIT warmup=$([ "$GOW3_BACKGROUND_WARMUP" = 0 ] && echo off || echo safe) gpu_submits=$GOW3_VK_MAX_IN_FLIGHT pending_tick_cache=$GOW3_MALI_CACHED_PENDING_TICKS image_barrier_split=$GOW3_MALI_IMAGE_BARRIER_SPLIT local_buffer_barriers=$GOW3_MALI_LOCAL_BUFFER_BARRIERS image_rar_elide=$GOW3_MALI_IMAGE_RAR_ELIDE frames_ahead=$GOW3_FRAMES_AHEAD deferred=$GOW3_DEFERRED_READBACK stale=$GOW3_STALE_READBACK canonical_index=$GOW3_MALI_CANONICAL_INDEX_BIND hot_shape_protect=$GOW3_MALI_PROTECT_HOT_IMAGE_SHAPES partial_views=off capture=$GOW3_MALI_AUTOCAPTURE cpu_snapshots=$GOW3_MALI_CPU_SNAPSHOTS trace=$GOW3_MALI_VISUAL_TRACE probe=$GOW3_MALI_PRESENT_PROBE app_trace=$GOW3_MALI_PRESENT_TRACE present_reduce=$GOW3_MALI_PRESENT_REDUCE gc_clean_first=$GOW3_MALI_GC_CLEAN_FIRST gc_pressure_pct=$GOW3_MALI_GC_PRESSURE_PCT gc_trigger_pct=$GOW3_MALI_GC_TRIGGER_PCT prep_workers=$GOW3_PREP_WORKERS pm4_checksum_always=$GOW3_PM4_CHECKSUM_ALWAYS pm4_dirty_always=$GOW3_PM4_DIRTY_ALWAYS fex_l2=$GOW3_FEX_L2_CACHE pm4_idle_us=$GOW3_MALI_PM4_IDLE_BACKOFF_US pm4_yield_batch=$GOW3_MALI_PM4_YIELD_BATCH inline_texture_sets=$GOW3_MALI_INLINE_TEXTURE_SETS ubo=$GOW3_UBO afbc_color_rt=$GOW3_MALI_AFBC_COLOR_RT bc_pool=$GOW3_MALI_BC_IMAGE_POOL rgba128_pool=$GOW3_MALI_RGBA128_IMAGE_POOL transient_pool=$GOW3_MALI_TRANSIENT_IMAGE_POOL transient_rebind_last=$GOW3_MALI_TRANSIENT_REBIND_LAST memory_rebind=$GOW3_MALI_REBIND_RETIRED_MEMORY scene_retention=$GOW3_MALI_SCENE_IMAGE_RETENTION bc_alias_retire=$GOW3_MALI_BC_ALIAS_RETIRE eager_completed_retire=$GOW3_MALI_EAGER_COMPLETED_RETIRE vma_block_mib=$GOW3_MALI_VMA_BLOCK_MIB async_ahb=$GOW3_MALI_ASYNC_PRESENT panvk_gpu_waits=$PANVK_KBASE_GPU_SEMAPHORE_WAITS panvk_tiler_recycle=$PANVK_KBASE_SKIP_HEAP_OPS panvk_zs_preload=$PANVK_ZS_PRELOAD_ALWAYS perf_stats=$GOW3_MALI_PERF_STATS frame_stats=$GOW3_FRAME_STATS videodec_nv12_direct=$GOW3_VIDEODEC_NV12_DIRECT sampling=1/32 report=5s native_ahb=$GOW3_MALI_NATIVE_AHB ahb_output=${GOW3_SCREEN_W:-0}x${GOW3_SCREEN_H:-0} buffers=$GOW3_PRESENT_BUFFERS fast_copy=$GOW3_MALI_AHB_FAST_COPY"
    fi
    ;;
esac
# End Mali PanVK safe profile.
echo "Bloodframe: state=$GOW3_LSFG_STATE_FILE dll=$([ -s "$GOW3_LSFG_DLL" ] && echo available || echo missing) lib=$([ -s "$GOW3_LSFG_LIB" ] && echo available || echo missing)"

# Use the patch list already checked against the prepared executable. Refuse
# an explicit 8K request if any required site or its memory budget failed.
if [ "$(setting render_resolution)" = 8K ]; then
    case ";${GOW3_PATCHES:-};" in *";Resolution Patch - 8K;"*) ;; *)
        echo "8K EXPERIMENTAL: eboot/available RAM not validated; refusing launch" >&2
        exit 3
    esac
fi
echo "GOW3_NATIVE_RESOLUTION: status=${GOW3_RESOLUTION_STATUS:-unknown} patch=${GOW3_PATCH_INPUT_RES:-standard}"
echo "Game language: system_param=${GOW3_LANGUAGE:-1} (1=English, 7=Portuguese, 17=Portuguese-Brazil)"
# The retail pool is 5056 MiB; the resolution/texture patches ask for more (7104+ for the default
# set). On a phone RAM is the binding constraint: lower the patch set / resolution if the app is
# killed. See docs/ANDROID_PORT.md.
export GOW3_DMEM_MB=${GOW3_DMEM_MB:-0}; [ "${GOW3_DMEM_MB:-0}" -ge 5056 ] 2>/dev/null || export GOW3_DMEM_MB=7104
export GOW3_VBLANK_HZ=${GOW3_VBLANK_HZ:-0}; [ "${GOW3_VBLANK_HZ:-0}" -ge 1 ] 2>/dev/null || export GOW3_VBLANK_HZ=60
echo "Texture integrity: title=${GOW3_GAME_TITLE:-unknown} version=${GOW3_GAME_VERSION:-unknown} patch=${GOW3_PATCH_STATUS:-unknown} shadows=${GOW3_SHADOWS_REQUESTED:-unknown}(${GOW3_SHADOWS_STATUS:-unknown}) readback_linear=${GOW3_READBACK_LINEAR:-1}(${GOW3_READBACK_LINEAR_SOURCE:-unknown}) deferred=${GOW3_DEFERRED_READBACK:-unknown} stale=${GOW3_STALE_READBACK:-unknown} dmem=${GOW3_DMEM_MB}MiB vblank=${GOW3_VBLANK_HZ}Hz turnip=${turnip}"
profile_file="$out/texture-profile.json"
profile_supported=false
case "${GOW3_PATCH_STATUS:-}" in validated|partial-signature-discovery) profile_supported=true ;; esac
printf '%s\n' "{\"title_id\":\"${GOW3_GAME_TITLE:-unknown}\",\"app_version\":\"${GOW3_GAME_VERSION:-unknown}\",\"eboot_sha256\":\"${GOW3_EBOOT_SHA256:-unavailable}\",\"supported\":${profile_supported},\"reason\":\"${GOW3_PATCH_STATUS:-unknown}\"}" > "$profile_file"
"$python" "$base/scripts/texture_diagnostics.py" --out "$out/texture_integrity.json" --profile "$profile_file" --turnip "${turnip}" --dmem "${GOW3_DMEM_MB}" --vblank "${GOW3_VBLANK_HZ}" --vulkan-status "${vulkan_status}"


cd "$base"
echo "Bionic: driver=$turnip chip=$chip; starting God of War III"
set -- "$aot/boot-native.bin"
"$probe" "$@" --content-profile "$out/content.bin" \
    --app0 "$game" --user "$base/user" --timeout "${GOW3_TIMEOUT:-0}"
