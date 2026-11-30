// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>
#include <xxhash.h>
#include "video_core/amdgpu/liverpool.h"

#include "gow3_toggles.h"
#include "common/assert.h"
#include "common/debug.h"
#include "common/div_ceil.h"
#include "common/hash.h"
#include "common/scope_exit.h"
#include "core/emulator_settings.h"
#include "core/memory.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/page_manager.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_wait_diagnostics.h"
#include "video_core/renderer_vulkan/vk_mali_perf_stats.h"
#include "video_core/texture_cache/aliasing.h"
#include "video_core/texture_cache/host_compatibility.h"
#include "video_core/texture_cache/texture_cache.h"
#include <vulkan/vulkan_format_traits.hpp>
#include "video_core/texture_cache/tile_manager.h"

#if defined(__ANDROID__) && defined(__aarch64__)
extern "C" int runtime_memory_store_backing_scalar(uintptr_t address, uint64_t size, uint64_t value);
extern "C" int runtime_memory_store_backing_vector(uintptr_t address, uint64_t low, uint64_t high);
#endif

namespace VideoCore {

static constexpr u64 PageShift = 12;
static constexpr u64 NumFramesBeforeRemoval = 32;

// A single RG16F texel has four defined bytes even with a padded guest row.
// The measured GoW3 exposure render target has pitch=128, not pitch=1.
// Vulkan copies only the extent, not padding after the final texel.
static bool IsMaliExposureReadback(const ImageInfo& i) {
    return i.size.width == 1 && i.size.height == 1 && i.size.depth == 1 &&
        i.resources.layers == 1 && i.resources.levels >= 1 && i.num_samples == 1 &&
        i.pixel_format == vk::Format::eR16G16Sfloat && i.num_bits == 32 &&
        !i.props.is_depth && i.pitch >= 1 && i.guest_address && i.guest_size >= 4;
}

static u32 ImageDownloadBytes(const ImageInfo& i, bool mali) {
    if (mali && IsMaliExposureReadback(i)) return 4;
    return i.pitch * i.size.height * i.size.depth * i.resources.layers * (i.num_bits / 8);
}

// The Vulkan copy leaves row padding undefined. Preserve it in guest memory.
// Restrict the new row publication to ordinary uncompressed 2D color copies;
// the existing tiny tiled readback convention is retained, not retiled here.
static u32 DefinedReadbackRowBytes(const ImageInfo& i, bool mali) {
    if (!mali || i.props.is_depth || i.num_samples != 1 ||
        i.resources.layers != 1 || i.size.depth != 1 || i.pitch <= i.size.width ||
        IsMaliExposureReadback(i)) return 0;
    const auto block = vk::blockExtent(i.pixel_format);
    if (block[0] != 1 || block[1] != 1 || vk::blockSize(i.pixel_format) != i.num_bits / 8)
        return 0;
    return i.size.width * (i.num_bits / 8);
}

static void PublishReadbackRows(VAddr address, const Vulkan::StagingBufferRef& staging,
                                u64 size, u32 row_bytes, u32 row_pitch) {
    auto* memory = Core::Memory::Instance();
    if (!row_bytes || !row_pitch) {
        memory->TryWriteBacking(std::bit_cast<u8*>(address), staging.mapped, size);
        return;
    }
    ASSERT(row_bytes <= row_pitch && size % row_pitch == 0);
    for (u64 offset = 0; offset < size; offset += row_pitch)
        memory->TryWriteBacking(std::bit_cast<u8*>(address + offset),
                                staging.mapped + offset, row_bytes);
}

TextureCache::TextureCache(const Vulkan::Instance& instance_, Vulkan::Scheduler& scheduler_,
                           Vulkan::Runtime& runtime_, AmdGpu::Liverpool* liverpool_,
                           BufferCache& buffer_cache_, PageManager& tracker_)
    : instance{instance_}, scheduler{scheduler_}, runtime{runtime_}, liverpool{liverpool_},
      buffer_cache{buffer_cache_}, tracker{tracker_}, blit_helper{instance, scheduler},
      tile_manager{instance, scheduler, runtime, buffer_cache.GetStreamBuffer()},
      readback_linear_images{EmulatorSettings.IsReadbackLinearImagesEnabled()} {

    std::printf("GPU: deferred image readback %s (64 copies, 64 MiB pending limit)%s\n",
                deferred_readbacks ? "enabled" : "disabled",
                stale_readbacks ? "; CPU reads use the previous frame's copy" : "");

    // Explicit image consumers supply the full byte range. CPU fault ranges
    // remain page-granular in strict mode, so never unwatch them early.
    mali_exact_readback_ranges = std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    const char* sampler_memo_option = std::getenv("GOW3_MALI_SAMPLER_MEMO");
    mali_sampler_memo_enabled = std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetVendorID() == 0x13B5 &&
        (!sampler_memo_option || sampler_memo_option[0] != '0');

    // The PanVK Android packages differ substantially in BCn support:
    // some advertise none, others transcode BC1-7. The guest image alias
    // rejection is NOT evidence of decompression. Query the selected Vulkan
    // driver once here, with no per-frame probes or extra image allocation.
    if (instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5) {
        const auto bc1 = instance.GetPhysicalDevice()
                             .getFormatProperties(vk::Format::eBc1RgbaUnormBlock)
                             .optimalTilingFeatures;
        const auto bc3 = instance.GetPhysicalDevice()
                             .getFormatProperties(vk::Format::eBc3UnormBlock)
                             .optimalTilingFeatures;
        std::printf("MALI_BCN_CAPS bc1_sampled=%d bc1_transfer_dst=%d "
                    "bc3_sampled=%d bc3_transfer_dst=%d\n",
                    int(bool(bc1 & vk::FormatFeatureFlagBits::eSampledImage)),
                    int(bool(bc1 & vk::FormatFeatureFlagBits::eTransferDst)),
                    int(bool(bc3 & vk::FormatFeatureFlagBits::eSampledImage)),
                    int(bool(bc3 & vk::FormatFeatureFlagBits::eTransferDst)));
    }

    u32 max_samplers = instance.GetMaxSamplerAllocationCount();
    trigger_gc_samplers = max_samplers * 3 / 4;
    pressure_gc_samplers = max_samplers * 7 / 8;
    critical_gc_samplers = max_samplers * 15 / 16;

    // Set up garbage collection parameters.
    if (!instance.CanReportMemoryUsage()) {
        trigger_gc_memory = 0;
        pressure_gc_memory = DEFAULT_PRESSURE_GC_MEMORY;
        critical_gc_memory = DEFAULT_CRITICAL_GC_MEMORY;
        return;
    }

    const s64 device_local_memory = static_cast<s64>(instance.GetTotalMemoryBudget());
    const s64 min_spacing_expected = device_local_memory - 1_GB;
    const s64 min_spacing_critical = device_local_memory - 512_MB;
    const s64 mem_threshold = std::min<s64>(device_local_memory, TARGET_GC_THRESHOLD);
    const s64 min_vacancy_expected = (6 * mem_threshold) / 10;
    const s64 min_vacancy_critical = (2 * mem_threshold) / 10;
    pressure_gc_memory = static_cast<u64>(
        std::max<u64>(std::min(device_local_memory - min_vacancy_expected, min_spacing_expected),
                      DEFAULT_PRESSURE_GC_MEMORY));
    critical_gc_memory = static_cast<u64>(
        std::max<u64>(std::min(device_local_memory - min_vacancy_critical, min_spacing_critical),
                      DEFAULT_CRITICAL_GC_MEMORY));
    trigger_gc_memory = static_cast<u64>((device_local_memory - mem_threshold) / 2);
}

TextureCache::~TextureCache() {
    if (deferred_readbacks) {
        scheduler.Finish();
        std::scoped_lock lock{readback_mutex};
        RetireReadbacks();
        if (tiny_prefetch) {
            runtime.GetStagingPool().FreeDeferred(tiny_prefetch->copy.staging, tiny_prefetch->tick);
            tiny_prefetch.reset();
        }
    }
}

template <bool track>
void TextureCache::WatchReadback(VAddr address, u64 size) {
    if (stale_readbacks) {
        tracker.UpdatePageWatchers<track, false>(address, size);
    } else {
        tracker.UpdatePageWatchers<track, true>(address, size);
    }
}

void TextureCache::RetireReadbacks(bool refresh) {
    // One timeline query for the entire retired prefix; its completion also
    // proves all earlier entries. Do not query a not-yet-submitted tick.
    if (const auto oldest = pending_readbacks.OldestTick(); refresh && oldest)
        (void)scheduler.IsFree(oldest);
    const auto completed = scheduler.GetWorkSemaphore()->KnownGpuTick();
    pending_readbacks.Retire([completed](u64 tick) { return tick <= completed; },
        [this](auto& entry) {
            if (entry.valid) {
                entry.payload.Invalidate();
                if (mali_exact_readback_ranges && entry.size == 4) {
                    static u64 exposure_samples = 0;
                    const u64 n = ++exposure_samples;
                    if (n <= 4 || (n & 255u) == 0) {
                        u32 value{};
                        std::memcpy(&value, entry.payload.mapped, sizeof(value));
                        std::printf("GOW3_MALI_SMALL_READBACK addr=%llx tick=%llu raw=%08x count=%llu\n",
                            (unsigned long long)entry.address, (unsigned long long)entry.tick,
                            value, (unsigned long long)n);
                    }
                }
                PublishReadbackRows(entry.address, entry.payload, entry.size,
                                    entry.row_bytes, entry.row_pitch);
                if (entry.watched) WatchReadback<false>(entry.address, entry.size);
                ++readbacks_completed;
            }
            runtime.GetStagingPool().FreeDeferred(entry.payload, entry.tick);
        });
    has_pending_readbacks.store(pending_readbacks.Bytes() != 0, std::memory_order_release);
}

bool TextureCache::MayDisjointTinyStore(VAddr address, u64 size) {
    if (!UsesMaliStaleReadbacks() || !HasPendingReadbacks()) return false;
    std::unique_lock lock{readback_mutex, std::try_to_lock};
    return lock.owns_lock() && pending_readbacks.IsDisjointTinyStore(address, size);
}

bool TextureCache::TryDisjointTinyStore(VAddr address, u64 size, u64 value, u64 high) {
#if defined(__ANDROID__) && defined(__aarch64__)
    // Called on the command owner after the draw pipe is drained. Stay on
    // the existing stale-readback policy: no read access is newly permitted.
    if (!UsesMaliStaleReadbacks() || !HasPendingReadbacks()) return false;
    std::unique_lock readback_lock{readback_mutex};
    static u64 rejected[4]{};
    const auto reject = [&](unsigned reason) {
        const auto count = ++rejected[reason];
        if (count <= 4 || (count & 1023u) == 0)
            std::printf("GOW3_MALI_DISJOINT_REJECT reason=%u bytes=%llu count=%llu\n",
                        reason, (unsigned long long)size, (unsigned long long)count);
        return false;
    };
    if (!pending_readbacks.IsDisjointTinyStore(address, size)) return reject(0);
    // Buffer ownership is page-granular. Never bypass a real GPU dirty page,
    // nor overwrite any registered image (even if it is not pending).
    if (buffer_cache.IsRegionGpuModified(address & ~u64{4095}, 4096)) return reject(1);
    {
        std::scoped_lock image_lock{mutex};
        bool image_overlap = false;
        ForEachImageInRegion(address, size, [&](ImageId, Image&) { image_overlap = true; });
        if (image_overlap) return reject(2);
    }
    // Use the existing CPU invalidation path without resolving page-only
    // texture readbacks. No other GPU command can acquire ownership here.
    buffer_cache.InvalidateMemory(address, size, true);
    if (!(size == 16 ? runtime_memory_store_backing_vector(address, value, high)
                    : runtime_memory_store_backing_scalar(address, size, value))) return reject(3);
    static u64 bypassed = 0;
    const auto count = ++bypassed;
    if (count <= 8 || (count & 1023u) == 0)
        std::printf("GOW3_MALI_DISJOINT_STORE address=%llx bytes=%llu count=%llu\n",
                    (unsigned long long)address, (unsigned long long)size, (unsigned long long)count);
    return true;
#else
    (void)address; (void)size; (void)value; (void)high;
    return false;
#endif
}

bool TextureCache::ResolveReadbacks(VAddr address, u64 size, bool assume_locks,
                                    ReadbackSource source, bool backing_only) {
    if (!deferred_readbacks || !has_pending_readbacks.load(std::memory_order_acquire)) return false;
    // PC b776be7: exact-byte image consumers must not wait for another image
    // sharing only the same tracking page. CPU accesses retain page protection.
    // ImageRefresh also hashes guest virtual addresses. Unlike the resolved
    // backing upload, a hash can fault on a different readback on that page.
    // Keep page semantics there, and exact ranges only on paths that do not
    // dereference the protected virtual view.
    const bool exact = ExactReadbackWaits() &&
        (source == ReadbackSource::BufferForImage || source == ReadbackSource::ImageFree ||
         (UsesMaliStaleReadbacks() && backing_only &&
          (source == ReadbackSource::BufferObtain || source == ReadbackSource::BufferUpload)));
    {
        std::scoped_lock lock{readback_mutex};
        // Keep Mali pages write-protected until publication. Releasing the
        // page for a disjoint write also leaves later overlapping writes
        // unprotected against the copy that is still pending.
        if (stale_readbacks && !UsesMaliStaleReadbacks() && source == ReadbackSource::CpuWrite) {
            readbacks_released += pending_readbacks.ReleaseOutside(address, size, 64_KB,
                [this](auto& entry) { WatchReadback<false>(entry.address, entry.size); });
        }
        if (!pending_readbacks.RequiredTick(address, size, exact)) return false;
    }
    const auto resolve = [this, address, size, source, exact] {
        const bool diag = Vulkan::WaitDiagnostics::TickProfileEnabled();
        std::unique_lock lock{readback_mutex};
        bool waited = false;
        u64 wait_ns = 0;
        if (diag && (source == ReadbackSource::CpuRead || source == ReadbackSource::CpuWrite)) {
            // Which copied image the CPU touched while its copy was pending.
            for (auto& image : readback_images) {
                // CPU faults report a small access on a protected PAGE, not
                // necessarily the exact bytes of the copied image.
                if (image.copies && address < ((image.address + image.Bytes() + 4095) & ~u64{4095}) &&
                    (image.address & ~u64{4095}) < address + size) {
                    ++image.cpu_accesses;
                    if (image.width == 1 && image.height == 1) {
                        static u64 samples = 0;
                        if (++samples <= 8 || (samples & 511u) == 0)
                            std::printf("GOW3_TINY_CONSUMER image=%llx access=%llx size=%llu exact_overlap=%d source=%u\n",
                                (unsigned long long)image.address, (unsigned long long)address,
                                (unsigned long long)size,
                                int(address < image.address + image.Bytes() &&
                                    image.address < address + size), unsigned(source));
                    }
                }
            }
        }
        Gow3Stats::Timer readback_timer{Gow3Stats::t_readback_wait};
        // Keep publication/page watchers serialized, but NEVER hold this
        // mutex while a GPU wait may flush commands or join host copy workers.
        // Recheck the required range after reacquiring: Unmap/Cancel can run
        // concurrently. The GPU command thread still owns scheduler recording.
        RetireReadbacks();
        while (const u64 tick = pending_readbacks.RequiredTick(address, size, exact)) {
            ++readbacks_waited;
            waited = true;
            const auto start = diag ? std::chrono::steady_clock::now()
                                    : std::chrono::steady_clock::time_point{};
            // Snapshot the exact blocking entry while protected. Only scalar
            // values cross the unlock; no queue pointer survives the wait.
            const auto* blocking = pending_readbacks.RequiredEntry(address, size, exact);
            const Vulkan::Semaphore::ReadbackWaitContext context{
                address, size, static_cast<u64>(source), tick,
                blocking ? blocking->address : 0, blocking ? blocking->size : 0,
                blocking ? blocking->image_uid : 0};
            lock.unlock();
            {
                const Vulkan::Semaphore::ReadbackWaitScope wait_context{context};
                scheduler.Wait(tick);
            }
            lock.lock();
            if (diag) {
                wait_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                               std::chrono::steady_clock::now() - start).count();
            }
            RetireReadbacks();
        }
        if (diag) readback_sources.Record(source, waited, wait_ns, size);
    };
    if (assume_locks) resolve();
    else liverpool->SendCommand<true>(resolve);
    return true;
}

void TextureCache::CancelReadbacks(VAddr address, u64 size, bool exact) {
    if (!deferred_readbacks) return;
    std::scoped_lock lock{readback_mutex};
    // Unmap/cancel may run on a guest thread: invalidate here, release GPU
    // staging on the GPU owner thread. Do not publish a canceled snapshot.
    if (tiny_prefetch) {
        const u64 start = tiny_prefetch->copy.guest_address;
        const u64 end = start + tiny_prefetch->copy.size;
        const u64 begin = exact ? start : (start & ~u64{4095});
        const u64 limit = exact ? end : ((end + 4095) & ~u64{4095});
        if (size && address < limit && begin < address + size) tiny_prefetch->valid = false;
    }
    pending_readbacks.Cancel(address, size, [this](auto& entry) {
        if (entry.watched) WatchReadback<false>(entry.address, entry.size);
        ++readbacks_canceled;
    }, exact);
}

// gow3 (GOW3_PERF_DIAG): a request PartialHeightViews answered with a taller cached image.
void TextureCache::NotePartialView(const ImageInfo& request, const ImageInfo& used,
                                   BindingType binding) {
    ++partial_views;
    const auto same = [&](const PartialViewStat& s) {
        return s.address == request.guest_address && s.format == request.pixel_format &&
               s.used_format == used.pixel_format && s.used_height == used.size.height &&
               s.binding == binding;
    };
    auto slot = std::ranges::find_if(partial_view_stats, same);
    if (slot == partial_view_stats.end()) {
        slot = std::ranges::min_element(partial_view_stats, {}, &PartialViewStat::count);
        *slot = {request.guest_address, request.pixel_format, used.pixel_format, used.size.width,
                 used.size.height, request.size.height, request.size.height, 0, binding};
    }
    slot->min_height = std::min(slot->min_height, request.size.height);
    slot->max_height = std::max(slot->max_height, request.size.height);
    ++slot->count;
}

// gow3 (GOW3_PERF_DIAG): every 5 s, the images FindImage created most often. Takes `mutex`
// (held by FindImage), so it runs before ProcessDownloadImages takes readback_mutex.
void TextureCache::ReportImageCreates() {
    const auto now = std::chrono::steady_clock::now();
    if (now - create_report < std::chrono::seconds(5)) {
        return;
    }
    create_report = now;
    std::scoped_lock lock{mutex};
    static constexpr const char* bindings[] = {"texture", "storage", "render target",
                                               "depth target", "video out"};
    std::printf("Image creates: %llu in 5 s\n", static_cast<unsigned long long>(images_created));
    std::ranges::sort(create_stats, std::greater{}, &CreateStat::count);
    for (u32 i = 0; i < 8 && create_stats[i].count; ++i) {
        const auto& s = create_stats[i];
        std::printf("  %u x %#llx %ux%u %s pitch %u tile %u as %s%s: %s", s.count,
                    static_cast<unsigned long long>(s.address), s.width, s.height,
                    vk::to_string(s.format).c_str(), s.pitch, s.tile, bindings[u32(s.binding)],
                    s.needs_native ? "" : " (sampled)", s.reason);
        if (s.overlaps) {
            std::printf(" (%u cached; was %#llx %ux%u %s pitch %u tile %u)", s.overlaps,
                        static_cast<unsigned long long>(s.prev_address), s.prev_width,
                        s.prev_height, vk::to_string(s.prev_format).c_str(), s.prev_pitch,
                        s.prev_tile);
        }
        std::printf("\n");
    }
    create_stats = {};
    images_created = 0;
    std::printf("Partial height views: %llu in 5 s\n", static_cast<unsigned long long>(partial_views));
    std::ranges::sort(partial_view_stats, std::greater{}, &PartialViewStat::count);
    for (u32 i = 0; i < 8 && partial_view_stats[i].count; ++i) {
        const auto& s = partial_view_stats[i];
        std::printf("  %u x %#llx %s rows %u-%u as %s, on %ux%u %s\n", s.count,
                    static_cast<unsigned long long>(s.address), vk::to_string(s.format).c_str(),
                    s.min_height, s.max_height, bindings[u32(s.binding)], s.used_width,
                    s.used_height, vk::to_string(s.used_format).c_str());
    }
    partial_view_stats = {};
    partial_views = 0;
}

void TextureCache::PrefetchTinyReadback(ImageId image_id) {
    // Previous-copy reads do not stall, but writes sharing the exposure
    // page still can. Start this exact 4-byte copy at its producer.
    static const bool enabled = [] {
        const char* opt = std::getenv("GOW3_MALI_TINY_PRODUCER_PREFETCH");
        const char* pipe = std::getenv("GOW3_DRAW_PIPE");
        return (!opt || opt[0] != '0') && !(pipe && pipe[0] == '1');
    }();
    if (!enabled || !mali_exact_readback_ranges || !deferred_readbacks ||
        !readback_linear_images || !image_id) return;
    // Same lock order as ProcessDownloadImages. This runs only after a
    // complete draw and ResetBindings, never in a resource binding callback.
    bool submit = false;
    {
        std::scoped_lock readback_lock{readback_mutex};
        std::scoped_lock download_lock{download_images_mutex};
        if (!download_images.contains(image_id)) return;
        ++tiny_prefetch_attempts;
        const auto& image = slot_images[image_id];
        const auto& i = image.info;
        // EOP downloads mip zero of this exact physical image, even for an
        // aliased guest address. Alias membership alone does not change that
        // physical version; a later copy/write advances gpu_write_epoch.
        // Keep actual CPU/GPU dirty writes excluded. A MaybeCpuDirty flag
        // only records a page access outside the image: a real overlapping
        // invalidation clears alias_generation. Take revalidates the flags.
        const bool shape = IsMaliExposureReadback(i);
        const u32 reason = !shape ? 1 : !image.alias_generation ? 2 :
            !image.gpu_write_epoch ? 3 :
            True(image.flags & (ImageFlagBits::CpuDirty | ImageFlagBits::GpuDirty)) ? 4 :
            False(image.flags & ImageFlagBits::GpuModified) ? 5 : 0;
        if (reason) {
            ++tiny_prefetch_filter[reason];
            static u64 filter_samples = 0;
            if (++filter_samples <= 4 || (filter_samples & 511u) == 0)
                std::printf("GOW3_MALI_TINY_FILTER reason=%u addr=%llx extent=%ux%ux%u pitch=%u levels=%u layers=%u samples=%u fmt=%u flags=%x generation=%llu epoch=%llu\n",
                    reason, (unsigned long long)i.guest_address, i.size.width, i.size.height,
                    i.size.depth, i.pitch, i.resources.levels, i.resources.layers, i.num_samples,
                    u32(i.pixel_format), u32(image.flags),
                    (unsigned long long)image.alias_generation, (unsigned long long)image.gpu_write_epoch);
            return;
        }
        const u64 backing = std::bit_cast<u64>(image.GetImage());
        if (tiny_prefetch && tiny_prefetch->valid &&
            tiny_prefetch->uid == image.image_uid && tiny_prefetch->generation == image.alias_generation &&
            tiny_prefetch->epoch == image.gpu_write_epoch && tiny_prefetch->backing == backing) return;
        if (tiny_prefetch) {
            runtime.GetStagingPool().FreeDeferred(tiny_prefetch->copy.staging);
            tiny_prefetch.reset();
        }
        if (auto copy = RecordImageDownload(image_id)) {
            // DownloadImage may select a different backing; store the actual
            // post-transition identity, not the pre-transition handle.
            tiny_prefetch = TinyPrefetch{*copy, scheduler.CurrentTick(), image.image_uid,
                image.alias_generation, image.gpu_write_epoch, std::bit_cast<u64>(image.GetImage()), true};
            ++tiny_prefetch_submits;
            submit = true;
        }
    }
    if (submit) {
        // Submit at the producer, not at the later EOP; no CPU wait or guest
        // write. The original download_images entry remains pending until EOP.
        scheduler.Flush();
    }
}

std::optional<TextureCache::PendingDownload> TextureCache::TakeTinyPrefetch(
    const Image& image, u64 size, u64& tick) {
    if (!tiny_prefetch || tiny_prefetch->copy.guest_address != image.info.guest_address)
        return std::nullopt;
    auto pre = *tiny_prefetch;
    tiny_prefetch.reset();
    if (!pre.valid || pre.copy.size != size || pre.uid != image.image_uid ||
        pre.generation != image.alias_generation || pre.epoch != image.gpu_write_epoch ||
        pre.backing != std::bit_cast<u64>(image.GetImage()) ||
        True(image.flags & (ImageFlagBits::CpuDirty | ImageFlagBits::GpuDirty)) ||
        False(image.flags & ImageFlagBits::GpuModified) ||
        pending_readbacks.NewestTick() > pre.tick) {
        // Keep the old allocation GPU-live until a later confirmed tick.
        // Fall back to the ordinary, current-version EOP copy.
        ++tiny_prefetch_rejects;
        runtime.GetStagingPool().FreeDeferred(pre.copy.staging);
        return std::nullopt;
    }
    tick = pre.tick;
    ++tiny_prefetch_reuses;
    static u64 reused = 0;
    if (++reused <= 8 || (reused & 255u) == 0)
        std::printf("GOW3_MALI_TINY_PREFETCH_REUSED count=%llu producer_tick=%llu eop_tick=%llu\n",
                    (unsigned long long)reused, (unsigned long long)tick,
                    (unsigned long long)scheduler.CurrentTick());
    return pre.copy;
}

// gow3: every copy is recorded first and the GPU is waited for once. A wait per image (as
// before) left the GPU mostly idle in God of War III's gameplay, at about 2 FPS.
void TextureCache::ProcessDownloadImages(bool tiny_only) {
    if (tiny_only && !deferred_readbacks) return;
    const auto tiny = [&](ImageId id) {
        const auto& i = slot_images[id].info;
        return i.size.width == 1 && i.size.height == 1 && i.size.depth == 1 &&
               i.resources.layers == 1 && ImageDownloadBytes(i, mali_exact_readback_ranges) <= 64;
    };
    if (!tiny_only && Vulkan::WaitDiagnostics::Enabled()) {
        ReportImageCreates();
    }
    if (deferred_readbacks) {
        // The BACHATA ARM64 download path only synchronizes when a GPU->CPU
        // transfer is actually required. This port used to drain ALL host
        // upload/copy workers every time ProcessDownloadImages() ran, even if
        // there was no image to download. On a CPU-limited Android device that
        // needlessly serializes FEX writes and Vulkan submission.
        //
        // Peek under its own lock, then release it BEFORE readback_mutex:
        // the non-empty path below takes readback_mutex before download_images_mutex.
        // Retiring previously queued GPU copies is independent of host uploads.
        bool has_new_downloads = false;
        {
            std::scoped_lock download_lock{download_images_mutex};
            has_new_downloads = !download_images.empty() &&
                (!tiny_only || std::ranges::any_of(download_images, tiny));
        }
        if (!has_new_downloads) {
            if (has_pending_readbacks.load(std::memory_order_acquire)) {
                std::scoped_lock readback_lock{readback_mutex};
                RetireReadbacks();
            }
            return;
        }
        // New page watchers must only be installed after all host workers
        // have stopped reading the affected guest RAM: keep this wait.
        scheduler.WaitHostCopies();
        std::unique_lock readback_lock{readback_mutex};
        RetireReadbacks();
        std::unique_lock lock{download_images_mutex};
        bool retire_prefetched = false;
        for (auto it = download_images.begin(); it != download_images.end();) {
            const ImageId image_id = *it;
            if (tiny_only && !tiny(image_id)) { ++it; continue; }
            const auto& image = slot_images[image_id];
            if (False(image.flags & ImageFlagBits::GpuModified)) {
                it = download_images.erase(it);
                continue;
            }
            const u64 size = ImageDownloadBytes(image.info, mali_exact_readback_ranges);
            // Strict duplicate suppression only when the GPU producer version,
            // physical image, and latest pending copy are all identical.
            // A submitted copy of that version is just as valid as one
            // recorded in the current tick. A new GPU write changes the epoch.
            static const bool dedup = [] {
                const char* value = std::getenv("GOW3_MALI_READBACK_VERSION_DEDUP");
                return value && value[0] == '1';
            }();
            if (dedup && image.alias_generation &&
                False(image.flags & (ImageFlagBits::Aliased | ImageFlagBits::Dirty)) &&
                image.last_readback_generation == image.alias_generation &&
                image.last_readback_write_epoch == image.gpu_write_epoch &&
                image.last_readback_backing == std::bit_cast<u64>(image.GetImage()) &&
                pending_readbacks.HasExactVersion(image.info.guest_address, size,
                    image.last_readback_tick, image.image_uid, image.alias_generation,
                    image.gpu_write_epoch)) {
                static u64 skipped = 0;
                if (++skipped <= 4 || (skipped & 255u) == 0)
                    std::printf("GOW3_MALI_READBACK_VERSION_DEDUP count=%llu\n", (unsigned long long)skipped);
                it = download_images.erase(it);
                continue;
            }
            if (const auto required = pending_readbacks.RequiredTickForSpace(size); required) {
                ++readbacks_waited;
                // Never wait/submit while holding either cache lock. A guest
                // unmap may erase the image meanwhile; reselect from the set.
                lock.unlock();
                readback_lock.unlock();
                scheduler.Wait(required);
                readback_lock.lock();
                RetireReadbacks();
                lock.lock();
                it = download_images.begin();
                continue;
            }
            it = download_images.erase(it);
            u64 copy_tick = scheduler.CurrentTick();
            if (auto copy = [&]() -> std::optional<PendingDownload> {
                    if (auto prefetched = TakeTinyPrefetch(image, size, copy_tick)) return prefetched;
                    auto result = RecordImageDownload(image_id);
                    copy_tick = scheduler.CurrentTick();
                    return result;
                }()) {
                if (!pending_readbacks.CanFit(copy->size)) {
                    ++readbacks_waited;
                    scheduler.Finish();
                    // Publish earlier overlapping downloads before the newer
                    // oversized copy. Its completed staging is safe to reuse.
                    RetireReadbacks();
                    copy->staging.Invalidate();
                    PublishReadbackRows(copy->guest_address, copy->staging, copy->size,
                                        copy->row_bytes, copy->row_pitch);
                    runtime.GetStagingPool().FreeDeferred(copy->staging, scheduler.CurrentTick() - 1);
                } else {
                    // Publish the queue entry before installing the watcher:
                    // a fault raised while protecting a page must find its tick.
                    pending_readbacks.Push(copy->guest_address, copy->size,
                        copy_tick, copy->staging,
                        image.image_uid, image.alias_generation, image.gpu_write_epoch,
                        copy->row_bytes, copy->row_pitch);
                    has_pending_readbacks.store(true, std::memory_order_release);
                    WatchReadback<true>(copy->guest_address, copy->size);
                    if (Vulkan::WaitDiagnostics::TickProfileEnabled()) {
                        // Which images go back to RAM each frame (the report lists the busiest).
                        auto* slot = std::ranges::find(readback_images, image.info.guest_address,
                                                       &ReadbackImageStat::address);
                        if (slot == readback_images.end()) {
                            slot = std::ranges::find(readback_images, VAddr{0}, &ReadbackImageStat::address);
                        }
                        if (slot != readback_images.end()) {
                            *slot = {image.info.guest_address, image.info.size.width,
                                     image.info.size.height, image.info.num_bits, slot->copies + 1,
                                     slot->cpu_accesses, image.info.pixel_format};
                        }
                    }
                    auto& tracked_image = slot_images[image_id];
                    tracked_image.last_readback_generation = tracked_image.alias_generation;
                    tracked_image.last_readback_write_epoch = tracked_image.gpu_write_epoch;
                    tracked_image.last_readback_backing = std::bit_cast<u64>(tracked_image.GetImage());
                    tracked_image.last_readback_tick = copy_tick;
                    ++readbacks_queued;
                    readbacks_peak_bytes = std::max(readbacks_peak_bytes, pending_readbacks.Bytes());
                    retire_prefetched |= copy_tick < scheduler.CurrentTick() &&
                        scheduler.GetWorkSemaphore()->KnownGpuTick() >= copy_tick;
                }
            }
        }
        lock.unlock();
        if (retire_prefetched) RetireReadbacks(false);
        if (!tiny_only && Vulkan::WaitDiagnostics::TickProfileEnabled()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - readback_report >= std::chrono::seconds(5)) {
                std::printf("Readback profile: queued %llu, completed %llu, demand/budget waits %llu, canceled %llu, pending %.2f MiB, peak %.2f MiB\n",
                    static_cast<unsigned long long>(readbacks_queued),
                    static_cast<unsigned long long>(readbacks_completed),
                    static_cast<unsigned long long>(readbacks_waited),
                    static_cast<unsigned long long>(readbacks_canceled),
                    pending_readbacks.Bytes() / 1048576.0, readbacks_peak_bytes / 1048576.0);
                readbacks_queued = readbacks_completed = readbacks_waited = readbacks_canceled = 0;
                readbacks_peak_bytes = pending_readbacks.Bytes();
                if (mali_exact_readback_ranges) {
                    std::printf("GOW3_MALI_TINY_PREFETCH attempts=%llu submits=%llu reused=%llu rejected=%llu\n",
                        (unsigned long long)tiny_prefetch_attempts, (unsigned long long)tiny_prefetch_submits,
                        (unsigned long long)tiny_prefetch_reuses, (unsigned long long)tiny_prefetch_rejects);
                    std::printf("GOW3_MALI_TINY_FILTER_SUMMARY shape=%llu generation=%llu epoch=%llu dirty=%llu not_modified=%llu\n",
                        (unsigned long long)tiny_prefetch_filter[1], (unsigned long long)tiny_prefetch_filter[2],
                        (unsigned long long)tiny_prefetch_filter[3], (unsigned long long)tiny_prefetch_filter[4],
                        (unsigned long long)tiny_prefetch_filter[5]);
                    tiny_prefetch_filter = {};
                    tiny_prefetch_attempts = tiny_prefetch_submits = tiny_prefetch_reuses = tiny_prefetch_rejects = 0;
                }
                readback_sources.Report(stdout);
                if (stale_readbacks) {
                    std::printf("Readback byte rule: %llu CPU writes went on without waiting\n",
                                static_cast<unsigned long long>(readbacks_released));
                    readbacks_released = 0;
                }
                std::ranges::sort(readback_images, std::greater{}, &ReadbackImageStat::copies);
                for (u32 i = 0; i < 4 && readback_images[i].copies; ++i) {
                    const auto& r = readback_images[i];
                    std::printf("Readback image %#llx: %ux%u, %u bits, %s, %u copies, %u CPU accesses "
                                "while pending\n",
                                static_cast<unsigned long long>(r.address), r.width, r.height, r.bits,
                                vk::to_string(r.format).c_str(), r.copies, r.cpu_accesses);
                }
                readback_images = {};
                readback_report = now;
            }
        }
        return;
    }
    std::unique_lock lk{download_images_mutex};
    boost::container::small_vector<PendingDownload, 16> pending;
    for (const ImageId image_id : download_images) {
        if (auto download = RecordImageDownload(image_id)) {
            pending.push_back(*download);
        }
    }
    download_images.clear();
    if (pending.empty()) {
        return;
    }
    scheduler.Finish();
    for (const PendingDownload& download : pending) {
        download.staging.Invalidate();
        PublishReadbackRows(download.guest_address, download.staging, download.size,
                            download.row_bytes, download.row_pitch);
        runtime.GetStagingPool().FreeDeferred(download.staging);
    }
}

void TextureCache::SubmitPendingReadbacks(bool tiny_only) {
    // In the previous-copy mode, EOP does not inject a separate submit.
    // The exposure producer prefetch already has its own ready tick.
    if (UsesMaliStaleReadbacks()) return;
    static const bool enabled = [] {
        const char* value = std::getenv("GOW3_MALI_EARLY_READBACK_SUBMIT");
        return value && value[0] == '1';
    }();
    if (!enabled || !deferred_readbacks ||
        !has_pending_readbacks.load(std::memory_order_acquire)) return;
    bool needs_submit = false;
    {
        std::scoped_lock lock{readback_mutex};
        needs_submit = pending_readbacks.NewestTick() == scheduler.CurrentTick();
        if (tiny_only && !pending_readbacks.HasSmallReadback(scheduler.CurrentTick(), 64)) return;
        static const bool coalesce = [] {
            const char* opt = std::getenv("GOW3_MALI_COALESCE_EOP_READBACK");
            return opt && opt[0] == '1';
        }();
        if (needs_submit && coalesce && pending_readbacks.Bytes() < 8_MB &&
            !pending_readbacks.HasSmallReadback(scheduler.CurrentTick(), 64) &&
            !(mali_exact_readback_ranges &&
              pending_readbacks.HasLargeReadback(scheduler.CurrentTick(), 128_KB))) {
            // Ordinary submission or actual CPU demand flushes these copies.
            // Keep every GPU copy, watched page and required guest value.
            needs_submit = false;
            static u64 avoided = 0;
            if (++avoided <= 4 || (avoided & 255u) == 0)
                std::printf("GOW3_MALI_READBACK_EOP_COALESCED count=%llu\n",
                    static_cast<unsigned long long>(avoided));
        }
    }
    // At an EOP/release event, start the GPU copy before the guest observes
    // its fence. This is a submission, not Finish; the data stays watched.
    // Normal OnSubmit already flushes and does not need an extra submission.
    if (needs_submit) scheduler.Flush();
}

std::optional<TextureCache::PendingDownload> TextureCache::RecordImageDownload(ImageId image_id) {
    Image& image = slot_images[image_id];
    if (False(image.flags & ImageFlagBits::GpuModified)) {
        return std::nullopt;
    }
    const bool compact_exposure = mali_exact_readback_ranges && IsMaliExposureReadback(image.info);
    const u32 download_size = ImageDownloadBytes(image.info, mali_exact_readback_ranges);
    ASSERT(download_size <= image.info.guest_size);
    const auto download =
        runtime.GetStagingPool().Request(download_size, MemoryType::HostCached, 16, true);
    const vk::BufferImageCopy image_download = {
        .bufferOffset = download.offset,
        .bufferRowLength = compact_exposure ? 0u : image.info.pitch,
        .bufferImageHeight = compact_exposure ? 0u : image.info.size.height,
        .imageSubresource =
            {
                .aspectMask = image.info.props.is_depth ? vk::ImageAspectFlagBits::eDepth
                                                        : vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = image.info.resources.layers,
            },
        .imageOffset = {0, 0, 0},
        .imageExtent = {image.info.size.width, image.info.size.height, image.info.size.depth},
    };
    runtime.DownloadImage(&image, download.buffer, std::span{&image_download, 1});
    if (compact_exposure) {
        static u64 copies = 0;
        if (++copies <= 4 || (copies & 511u) == 0)
            std::printf("GOW3_MALI_EXPOSURE_COPY addr=%llx pitch=%u bytes=%u count=%llu\n",
                (unsigned long long)image.info.guest_address, image.info.pitch, download_size,
                (unsigned long long)copies);
    }
    const u32 row_bytes = DefinedReadbackRowBytes(image.info, mali_exact_readback_ranges);
    const u32 row_pitch = row_bytes ? image.info.pitch * (image.info.num_bits / 8) : 0;
    if (row_bytes) {
        static u64 samples = 0;
        if (++samples <= 4 || (samples & 1023u) == 0)
            std::printf("GOW3_MALI_PADDED_READBACK addr=%llx row=%u pitch_bytes=%u height=%u count=%llu\n",
                        (unsigned long long)image.info.guest_address, row_bytes, row_pitch,
                        image.info.size.height, (unsigned long long)samples);
    }
    return PendingDownload{image.info.guest_address, download_size, download, row_bytes, row_pitch};
}

void TextureCache::DownloadImageMemory(ImageId image_id, bool sync) {
    Image& image = slot_images[image_id];
    ResolveReadbacks(image.info.guest_address, image.info.guest_size, true,
                     ReadbackSource::ImageDownload);
    if (False(image.flags & ImageFlagBits::GpuModified)) {
        return;
    }
    const bool compact_exposure = mali_exact_readback_ranges && IsMaliExposureReadback(image.info);
    const u32 download_size = ImageDownloadBytes(image.info, mali_exact_readback_ranges);
    ASSERT(download_size <= image.info.guest_size);
    const auto download =
        runtime.GetStagingPool().Request(download_size, MemoryType::HostCached, 16, !sync);
    const vk::BufferImageCopy image_download = {
        .bufferOffset = download.offset,
        .bufferRowLength = compact_exposure ? 0u : image.info.pitch,
        .bufferImageHeight = compact_exposure ? 0u : image.info.size.height,
        .imageSubresource =
            {
                .aspectMask = image.info.props.is_depth ? vk::ImageAspectFlagBits::eDepth
                                                        : vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = image.info.resources.layers,
            },
        .imageOffset = {0, 0, 0},
        .imageExtent = {image.info.size.width, image.info.size.height, image.info.size.depth},
    };
    runtime.DownloadImage(&image, download.buffer, std::span{&image_download, 1});
    const u32 row_bytes = DefinedReadbackRowBytes(image.info, mali_exact_readback_ranges);
    const u32 row_pitch = row_bytes ? image.info.pitch * (image.info.num_bits / 8) : 0;
    if (sync) {
        // A dirty-texture writeback always synchronizes the GPU: measure every
        // occurrence, not just 1/32, without a profiler thread or per-call log.
        const bool perf_download = Vulkan::MaliPerfStats::Enabled();
        const auto download_start = perf_download ? Vulkan::MaliPerfStats::Clock::now()
                                                  : Vulkan::MaliPerfStats::TimePoint{};
        scheduler.Finish();
        download.Invalidate();
        PublishReadbackRows(image.info.guest_address, download, download_size, row_bytes, row_pitch);
        if (perf_download)
            Vulkan::MaliPerfStats::Record(
                Vulkan::MaliPerfStats::Stage::SyncTextureDownload, download_start);
    } else {
        scheduler.DeferPriorityOperation(
            [this, device_addr = image.info.guest_address, download, download_size, row_bytes, row_pitch,
             completed_tick = scheduler.CurrentTick()] {
                download.Invalidate();
                PublishReadbackRows(device_addr, download, download_size, row_bytes, row_pitch);
                // PriorityPendingOpsThread has already waited for this exact tick.
                runtime.GetStagingPool().FreeDeferred(download, completed_tick);
            });
    }
}

// gow3: images sharing guest memory (aliases), ported from cuesta4/shadPS4 (eltutz) commit
// 189ca3b6. A write to one is copied into the others before they are read, as on the PS4,
// where they are the same memory.
static bool Covers(const Extent3D& extent, const ImageInfo& info) {
    return extent.width == info.size.width && extent.height == info.size.height &&
           extent.depth == info.size.depth;
}

static bool CanAlias(const Image& lhs, const Image& rhs) {
    return GetAliasCopyExtent(lhs.info, rhs.info) || GetAliasCopyExtent(rhs.info, lhs.info);
}

template <typename Func>
void TextureCache::ForEachAlias(const Image& image, Func&& func) {
    const auto page = page_table.find(image.info.guest_address >> Traits::PageBits);
    if (page == nullptr) {
        return;
    }
    for (const ImageId candidate_id : *page) {
        Image& candidate = slot_images[candidate_id];
        if (&candidate != &image && candidate.info.guest_address == image.info.guest_address &&
            CanAlias(candidate, image)) {
            func(candidate_id, candidate);
        }
    }
}

void TextureCache::SynchronizeAlias(ImageId image_id) {
    Image& dst = slot_images[image_id];
    if (False(dst.flags & ImageFlagBits::Aliased)) {
        return;
    }
    const auto state_it = alias_states.find(dst.info.guest_address);
    if (state_it == alias_states.end()) {
        return;
    }
    AliasState& state = state_it.value();
    if (!IsLiveImage(state.backing, state.backing_uid)) {
        if (!IsLiveImage(state.writer, state.writer_uid)) {
            state.ResetAuthority();
            return;
        }
        state.backing = state.writer, state.backing_uid = state.writer_uid;
        state.writer = {}, state.writer_uid = 0;
    }
    if (state.writer == image_id && state.writer_uid == dst.image_uid) {
        return;
    }
    if (!CommitAliasWriter(state)) {
        state.ResetAuthority();
        return;
    }
    Image& current = slot_images[state.backing];
    const std::optional extent = GetAliasCopyExtent(current.info, dst.info);
    if (state.backing == image_id || current.alias_generation <= dst.alias_generation || !extent) {
        return;
    }
    CopyAlias(state.backing, image_id, *extent);
    dst.alias_generation = current.alias_generation;
    const std::optional reverse = GetAliasCopyExtent(dst.info, current.info);
    if (reverse && Covers(*reverse, current.info) && !Covers(*extent, dst.info)) {
        state.backing = image_id, state.backing_uid = dst.image_uid;
    }
}

bool TextureCache::CommitAliasWriter(AliasState& state) {
    if (!state.writer) {
        return true;
    }
    if (!IsLiveImage(state.writer, state.writer_uid) ||
        !IsLiveImage(state.backing, state.backing_uid)) {
        return false;
    }
    Image& writer = slot_images[state.writer];
    Image& backing = slot_images[state.backing];
    if (state.writer != state.backing && writer.alias_generation > backing.alias_generation) {
        const std::optional extent = GetAliasCopyExtent(writer.info, backing.info);
        if (!extent) {
            return false;
        }
        CopyAlias(state.writer, state.backing, *extent);
        backing.alias_generation = writer.alias_generation;
    }
    state.writer = {}, state.writer_uid = 0;
    return true;
}

void TextureCache::CopyAlias(ImageId src_id, ImageId dst_id, const Extent3D& extent) {
    Image& dst = slot_images[dst_id];
    runtime.CopyAliasImage(&slot_images[src_id], &dst, {extent.width, extent.height, extent.depth});
    dst.flags |= ImageFlagBits::GpuModified;
    dst.flags &= ~ImageFlagBits::Dirty;
}

void TextureCache::PublishAliasWrite(ImageId image_id) {
    Image& image = slot_images[image_id];
    image.alias_generation = ++alias_generation;
    if (False(image.flags & ImageFlagBits::Aliased)) {
        return;
    }
    std::scoped_lock lock{mutex};
    AliasState& state = alias_states[image.info.guest_address];
    if (IsLiveImage(state.backing, state.backing_uid) &&
        !CanAlias(image, slot_images[state.backing])) {
        state.ResetAuthority();
    }
    state.members = std::max(state.members, 2u);
    if (state.writer == image_id && state.writer_uid == image.image_uid) {
        return;
    }
    if (IsLiveImage(state.backing, state.backing_uid)) {
        const ImageInfo& backing = slot_images[state.backing].info;
        const std::optional extent = GetAliasCopyExtent(image.info, backing);
        if (extent && Covers(*extent, backing)) {
            state.backing = image_id, state.backing_uid = image.image_uid;
        } else {
            state.writer = image_id, state.writer_uid = image.image_uid;
        }
    } else {
        state.backing = image_id, state.backing_uid = image.image_uid;
    }
}

void TextureCache::InvalidateAlias(Image& image) {
    image.alias_generation = 0;
    if (True(image.flags & ImageFlagBits::Aliased)) {
        if (const auto it = alias_states.find(image.info.guest_address); it != alias_states.end()) {
            it.value().ResetAuthority();
        }
    }
}

void TextureCache::MarkAsMaybeDirty(ImageId image_id, Image& image) {
    if (image.hash == 0) {
        // Initialize hash
        const u8* addr = std::bit_cast<u8*>(image.info.guest_address);
        image.hash = XXH3_64bits(addr, image.info.guest_size);
    }
    image.flags |= ImageFlagBits::MaybeCpuDirty;
    UntrackImage(image_id);
}

void TextureCache::InvalidateMemory(VAddr addr, size_t size) {
    std::scoped_lock lock{mutex};
    const auto pages_start = PageManager::GetPageAddr(addr);
    const auto pages_end = PageManager::GetNextPageAddr(addr + size - 1);
    ForEachImageInRegion(pages_start, pages_end - pages_start, [&](ImageId image_id, Image& image) {
        const auto image_begin = image.info.guest_address;
        const auto image_end = image.info.guest_address + image.info.guest_size;
        if (image.Overlaps(addr, size)) {
            // Modified region overlaps image, so the image was definitely accessed by this fault.
            // Untrack the image, so that the range is unprotected and the guest can write freely.
            InvalidateAlias(image);
            // A confirmed CPU write invalidates the old contents hash as
            // well as the GPU image. Otherwise a later MaybeCpuDirty pass can
            // compare against a pre-write hash and treat stale bytes as valid.
            image.hash = 0;
            image.flags |= ImageFlagBits::CpuDirty;
            UntrackImage(image_id);
        } else if (pages_end < image_end) {
            // This page access may or may not modify the image.
            // We should not mark it as dirty now. If it really was modified
            // it will receive more invalidations on its other pages.
            // Remove tracking from this page only.
            UntrackImageHead(image_id);
        } else if (image_begin < pages_start) {
            // This page access does not modify the image but the page should be untracked.
            // We should not mark this image as dirty now. If it really was modified
            // it will receive more invalidations on its other pages.
            UntrackImageTail(image_id);
        } else {
            // Image begins and ends on this page so it can not receive any more invalidations.
            // We will check it's hash later to see if it really was modified.
            MarkAsMaybeDirty(image_id, image);
        }
    });
}

void TextureCache::NoteBackingWrite(VAddr address, u64 size) {
    std::scoped_lock lock{backing_writes_mutex};
    backing_writes.emplace_back(address, size);
    has_backing_writes.store(true, std::memory_order_release);
}

void TextureCache::ApplyBackingWrites() {
    if (!has_backing_writes.load(std::memory_order_acquire)) {
        return;
    }
    std::vector<std::pair<VAddr, u64>> writes;
    {
        std::scoped_lock lock{backing_writes_mutex};
        writes.swap(backing_writes);
        has_backing_writes.store(false, std::memory_order_release);
    }
    // God of War III streams textures with GPU copies through large storage images over the
    // texture pool; their readbacks put the new texels in memory without a fault. Textures
    // there kept the old contents (yellow ground #138, missing textures #194) until a restart.
    for (const auto& [address, size] : writes) {
        ForEachImageInRegion(address, size, [&](ImageId image_id, Image& image) {
            // Images sharing memory with a GPU writer are synchronized by SynchronizeAlias.
            if (True(image.flags & (ImageFlagBits::GpuModified | ImageFlagBits::Aliased))) {
                return;
            }
            image.flags |= ImageFlagBits::CpuDirty;
            UntrackImage(image_id);
        });
    }
}

void TextureCache::InvalidateMemoryFromGPU(VAddr address, size_t max_size) {
    // Partial buffer writes still need the image's untouched bytes in guest memory.
    ResolveReadbacks(address, max_size, true, ReadbackSource::GpuPartialWrite);
    std::scoped_lock lock{mutex};
    ForEachImageInRegion(address, max_size, [&](ImageId image_id, Image& image) {
        // Only consider images that match base address.
        // TODO: Maybe also consider subresources
        if (image.info.guest_address != address) {
            return;
        }
        // Ensure image is reuploaded when accessed again.
        InvalidateAlias(image);
        image.flags |= ImageFlagBits::GpuDirty;
    });
}

void TextureCache::UnmapMemory(VAddr cpu_addr, size_t size) {
    CancelReadbacks(cpu_addr, size);
    std::scoped_lock lk{mutex};

    ImageIds deleted_images;
    ForEachImageInRegion(cpu_addr, size, [&](ImageId id, Image&) { deleted_images.push_back(id); });
    for (const ImageId id : deleted_images) {
        // TODO: Download image data back to host.
        FreeImage(id);
    }
}

ImageId TextureCache::ResolveDepthOverlap(const ImageInfo& requested_info, BindingType binding,
                                          ImageId cache_image_id) {
    auto& cache_image = slot_images[cache_image_id];

    if (!cache_image.info.props.is_depth && !requested_info.props.is_depth) {
        return {};
    }

    const bool stencil_match =
        requested_info.props.has_stencil == cache_image.info.props.has_stencil;
    const bool bpp_match = requested_info.num_bits == cache_image.info.num_bits;

    // If an image in the cache has less slices we need to expand it
    bool recreate = cache_image.info.resources < requested_info.resources;

    switch (binding) {
    case BindingType::Texture:
        // The guest requires a depth sampled texture, but cache can offer only Rxf. Need to
        // recreate the image.
        recreate |= requested_info.props.is_depth && !cache_image.info.props.is_depth;
        break;
    case BindingType::Storage:
        // If the guest is going to use previously created depth as storage, the image needs to be
        // recreated. (TODO: Probably a case with linear rgba8 aliasing is legit)
        recreate |= cache_image.info.props.is_depth;
        break;
    case BindingType::RenderTarget:
        // Render target can have only Rxf format. If the cache contains only Dx[S8] we need to
        // re-create the image.
        ASSERT(!requested_info.props.is_depth);
        recreate |= cache_image.info.props.is_depth;
        break;
    case BindingType::DepthTarget:
        // The guest has requested previously allocated texture to be bound as a depth target.
        // In this case we need to convert Rx float to a Dx[S8] as requested
        recreate |= !cache_image.info.props.is_depth;

        // The guest is trying to bind a depth target and cache has it. Need to be sure that aspects
        // and bpp match
        recreate |= cache_image.info.props.is_depth && !(stencil_match && bpp_match);
        break;
    default:
        break;
    }

    if (recreate) {
        auto new_info = requested_info;
        new_info.resources = std::max(requested_info.resources, cache_image.info.resources);
        new_info.UpdateSize();
        const auto new_image_id = slot_images.insert(instance, runtime, slot_image_views, new_info);
        RegisterImage(new_image_id);

        // SlotVector::insert may grow its contiguous storage and invalidate
        // cache_image. Resolve the source ID *after* inserting the new image;
        // otherwise depth/color copies can read a dangling image reference.
        // This is independent of GSR2 and applies to native rasterization.
        auto& source_after_insert = slot_images[cache_image_id];
        auto& new_image = slot_images[new_image_id];
        new_image.usage = source_after_insert.usage;
        new_image.flags &= ~ImageFlagBits::Dirty;
        // When creating a depth buffer through overlap resolution don't clear it on first use.
        new_image.info.meta_info.htile_clear_mask = 0;
        runtime.CopyColorAndDepth(&source_after_insert, &new_image);

        // Free the cache image.
        FreeImage(cache_image_id);
        return new_image_id;
    }

    // Will be handled by view
    return cache_image_id;
}

std::tuple<ImageId, int, int> TextureCache::ResolveOverlap(const ImageInfo& image_info,
                                                           BindingType binding,
                                                           ImageId cache_image_id,
                                                           ImageId merged_image_id,
                                                           bool native_reads) {
    auto& cache_image = slot_images[cache_image_id];
    const bool safe_to_delete =
        scheduler.CurrentTick() - cache_image.tick_accessed_last > NumFramesBeforeRemoval;
    // The default 32-tick retirement rule intentionally protects recent
    // images. With the G720 BC3<->RGBA128 guest surface re-use, a clean
    // retired image can outlive the corresponding Vulkan work and keep
    // hundreds of MB resident solely because its age is <32 ticks.
    // Only for 1-sample BC/non-BC layout transitions, release a clean image
    // after its GPU completion tick has *actually* retired. Never drop
    // GPU-written pixels or an image still bound by the current renderer.
    static const bool fast_mali_bc_retire = [this] {
        const char* opt = std::getenv("GOW3_MALI_BC_ALIAS_RETIRE");
        return std::getenv("GOW3_ANDROID_PORT") && instance.GetVendorID() == 0x13B5 &&
               (!opt || opt[0] == '1' || opt[0] == '2');
    }();
    const auto& old_info = cache_image.info;
    const bool is_bc_layout_pair =
        old_info.num_samples == 1 && image_info.num_samples == 1 &&
        (old_info.props.is_block != image_info.props.is_block) &&
        ((u32(old_info.tile_mode) == 8 && u32(image_info.tile_mode) == 13) ||
         (u32(old_info.tile_mode) == 13 && u32(image_info.tile_mode) == 8));
    const bool clean_alias_retirable =
        !safe_to_delete && fast_mali_bc_retire && is_bc_layout_pair &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
        cache_image.tick_accessed_last != 0 &&
        cache_image.tick_accessed_last < scheduler.CurrentTick() &&
        False(cache_image.flags & (ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified)) &&
        !cache_image.binding.is_target && !cache_image.binding.is_bound &&
        scheduler.IsFree(cache_image.tick_accessed_last);
    const bool can_retire_alias = safe_to_delete || clean_alias_retirable;

    // Equal address
    if (image_info.guest_address == cache_image.info.guest_address) {
        const u32 lhs_block_size = image_info.num_bits * image_info.num_samples;
        const u32 rhs_block_size = cache_image.info.num_bits * cache_image.info.num_samples;
        // gow3: the top rows of a cached image with the same layout. God of War III reads its
        // frame buffers as R8G8B8A8Uint with a height that changes every frame during Rage of
        // Sparta and weapon effects; as a "pool allocation" below, each read created and uploaded
        // a new ~8 MB image (FPS 120 -> 40).
        // - Only an integer view of another format: same-format requests here are real pool
        //   reuse (with them, normalized sampling read the wrong rows and blew out exposure).
        // - Only for shaders that read with integer coordinates (ImageResource::needs_native):
        //   normalized sampling of the taller image would read and clamp at the wrong rows.
        // - Known limit: the view keeps the cached size. A size query sees it, and accesses past
        //   the requested extent but inside the cached one reach the frame buffer instead of
        //   being dropped (robustImageAccess2 bounds by the taller image).
        const auto& a = image_info;
        const auto& b = cache_image.info;
        const auto is_integer = [](vk::Format format) {
            const std::string_view numeric = vk::componentNumericFormat(format, 0);
            return numeric == "UINT" || numeric == "SINT";
        };
        // Launcher: Performance, "Fast screen effects" (GOW3_PARTIAL_HEIGHT_VIEWS=0 turns it off).
        static const bool partial_views_enabled = [] {
            const char* value = std::getenv("GOW3_PARTIAL_HEIGHT_VIEWS");
            return !value || value[0] != '0';
        }();
        if (partial_views_enabled && !Gow3Toggle::Disabled(Gow3Toggle::PartialHeightViews) &&
            (binding == BindingType::Texture || binding == BindingType::Storage) && native_reads &&
            a.pixel_format != b.pixel_format && is_integer(a.pixel_format) &&
            lhs_block_size == rhs_block_size && a.pitch == b.pitch && a.tile_mode == b.tile_mode &&
            a.type == b.type && a.size.width <= b.size.width && a.size.height < b.size.height &&
            a.size.depth == 1 && b.size.depth == 1 && a.resources.levels == 1 &&
            a.resources.layers == 1 && b.resources.levels == 1 && b.resources.layers == 1 &&
            !a.props.is_block && !b.props.is_block && !a.props.is_depth && !b.props.is_depth &&
            IsVulkanFormatCompatible(b.pixel_format, a.pixel_format)) {
            // With partial images left from before at this address, FindImage's later iterations
            // compare the merged image against the taller ones, so the loop ends on the full
            // image (a taller non-integer image falls to the pool path and keeps the merged one).
            // Counted only on the request's own comparison (a is the merged image afterwards).
            if (Vulkan::WaitDiagnostics::Enabled() && !merged_image_id) {
                NotePartialView(a, b, binding);
            }
            return {cache_image_id, -1, -1};
        }
        // Different image layouts normally must not alias. But color-to-depth
        // and depth/stencil format conversions are handled by ResolveDepthOverlap
        // BELOW. R17 rejected them here first, so the native renderer never
        // rebuilt the target and could retain stale depth/color contents.
        // Permit only genuine aspect conversions; a same-aspect layout mismatch
        // must still be rejected rather than handed to the generic image pool.
        const bool depth_conversion =
            (a.props.is_depth != b.props.is_depth) ||
            (a.props.is_depth && b.props.is_depth &&
             (a.props.has_stencil != b.props.has_stencil || a.num_bits != b.num_bits));
        if (!depth_conversion &&
            (a.pitch != b.pitch || a.tile_mode != b.tile_mode ||
             a.array_mode != b.array_mode || a.bank_swizzle != b.bank_swizzle ||
             a.alt_tile != b.alt_tile || a.num_samples != b.num_samples)) {
            static u32 rejected_overlap_layout = 0;
            if (++rejected_overlap_layout <= 12 || rejected_overlap_layout % 1000 == 0) {
                // This is the PORT refusing unsafe alias reuse, not a
                // PanVK driver rejection or a failed BCn decode. Log both
                // Vulkan formats to identify whether BC1/BC3 is involved.
                std::printf("GOW3_TEXTURE_OVERLAP_LAYOUT_REJECT source=port_alias_guard "
                            "count=%u address=%#llx pitch=%u->%u tile=%u->%u "
                            "samples=%u->%u cached_format=%s requested_format=%s "
                            "cached_block=%u requested_block=%u safe_to_delete=%u "
                            "age_safe=%u gpu_modified=%u bound=%u target=%u last_tick=%llu "
                            "current_tick=%llu\n",
                            rejected_overlap_layout,
                            static_cast<unsigned long long>(a.guest_address),
                            b.pitch, a.pitch, u32(b.tile_mode), u32(a.tile_mode),
                            b.num_samples, a.num_samples,
                            vk::to_string(b.pixel_format).c_str(),
                            vk::to_string(a.pixel_format).c_str(),
                            u32(b.props.is_block), u32(a.props.is_block),
                            u32(can_retire_alias), u32(safe_to_delete),
                            u32(True(cache_image.flags & ImageFlagBits::GpuModified)),
                            u32(cache_image.binding.is_bound), u32(cache_image.binding.is_target),
                            (unsigned long long)cache_image.tick_accessed_last,
                            (unsigned long long)scheduler.CurrentTick());
            }
            if (clean_alias_retirable) {
                static u32 fast_retire_count = 0;
                if (++fast_retire_count <= 12 || fast_retire_count % 512 == 0)
                    std::printf("GOW3_BC_ALIAS_RETIRED count=%u address=%#llx "
                                "old_format=%s new_format=%s completed_gpu_tick=%llu\n",
                                fast_retire_count,
                                (unsigned long long)cache_image.info.guest_address,
                                vk::to_string(cache_image.info.pixel_format).c_str(),
                                vk::to_string(image_info.pixel_format).c_str(),
                                (unsigned long long)cache_image.tick_accessed_last);
            }
            if (can_retire_alias) {
                // Age alone is not proof of guest authority or no live binding.
                if (cache_image.binding.is_bound || cache_image.binding.is_target ||
                    True(cache_image.flags & ImageFlagBits::GpuModified))
                    return {merged_image_id, -1, -1};
                // This branch rejected a mismatched guest layout without
                // scheduling any GPU copy. An already-completed, clean image
                // may return its VkImage to the pool immediately. Every other
                // FreeImage caller (notably ExpandImage/CopyImage) keeps the
                // original deferred destruction semantics.
                const auto retired_address = a.guest_address;
                FreeImage(cache_image_id, clean_alias_retirable);
                if (rejected_overlap_layout <= 12 || rejected_overlap_layout % 1000 == 0)
                    std::printf("GOW3_TEXTURE_OVERLAP_RETIRED address=%#llx tick=%llu\n",
                        (unsigned long long)retired_address,
                        (unsigned long long)scheduler.CurrentTick());
            }
            return {merged_image_id, -1, -1};
        }

        if (image_info.BlockDim() != cache_image.info.BlockDim() ||
            lhs_block_size != rhs_block_size) {
            // Very likely this kind of overlap is caused by allocation from a pool.
            if (safe_to_delete) {
                FreeImage(cache_image_id);
            }
            return {merged_image_id, -1, -1};
        }

        if (const auto depth_image_id = ResolveDepthOverlap(image_info, binding, cache_image_id)) {
            return {depth_image_id, -1, -1};
        }

        // Compressed view of uncompressed image with same block size.
        if (image_info.props.is_block && !cache_image.info.props.is_block) {
            return {ExpandImage(image_info, cache_image_id), -1, -1};
        }

        if (image_info.guest_size == cache_image.info.guest_size &&
            (image_info.type == AmdGpu::ImageType::Color3D ||
             cache_image.info.type == AmdGpu::ImageType::Color3D)) {
            return {ExpandImage(image_info, cache_image_id), -1, -1};
        }

        const bool pow2_padding_only =
            image_info.props.is_pow2 != cache_image.info.props.is_pow2 &&
            image_info.tile_mode == cache_image.info.tile_mode &&
            image_info.size == cache_image.info.size &&
            image_info.pitch == cache_image.info.pitch && image_info.resources.levels == 1 &&
            cache_image.info.resources.levels == 1 && image_info.resources.layers == 1 &&
            cache_image.info.resources.layers == 1;

        // Size and resources are less than or equal, use image view.
        if (image_info.pixel_format != cache_image.info.pixel_format ||
            image_info.guest_size <= cache_image.info.guest_size || pow2_padding_only) {
            auto result_id = merged_image_id ? merged_image_id : cache_image_id;
            const auto& result_image = slot_images[result_id];
            const bool is_compatible =
                IsVulkanFormatCompatible(result_image.info.pixel_format, image_info.pixel_format);
            return {is_compatible ? result_id : ImageId{}, -1, -1};
        }

        // Size and resources are greater, expand the image.
        if (image_info.type == cache_image.info.type &&
            image_info.resources > cache_image.info.resources) {
            return {ExpandImage(image_info, cache_image_id), -1, -1};
        }

        // Size is greater but resources are not, because the tiling mode is different.
        // Likely the address is reused for a image with a different tiling mode.
        if (image_info.tile_mode != cache_image.info.tile_mode) {
            if (safe_to_delete) {
                FreeImage(cache_image_id);
            }
            return {merged_image_id, -1, -1};
        }

        // Enhanced debug logging for unreachable case
        // Calculate expected size based on format and dimensions
        u64 expected_size =
            (static_cast<u64>(image_info.size.width) * static_cast<u64>(image_info.size.height) *
             static_cast<u64>(image_info.size.depth) * static_cast<u64>(image_info.num_bits) / 8);
        LOG_ERROR(Render_Vulkan,
                  "Unresolvable image overlap with equal memory address:\n"
                  "=== OLD IMAGE (cached) ===\n"
                  "  Address:        {:#x}\n"
                  "  Size:           {:#x} bytes\n"
                  "  Format:         {}\n"
                  "  Type:           {}\n"
                  "  Width:          {}\n"
                  "  Height:         {}\n"
                  "  Depth:          {}\n"
                  "  Pitch:          {}\n"
                  "  Mip levels:     {}\n"
                  "  Array layers:   {}\n"
                  "  Samples:        {}\n"
                  "  Tile mode:      {:#x}\n"
                  "  Block size:     {} bits\n"
                  "  Is block-comp:  {}\n"
                  "  Guest size:     {:#x}\n"
                  "  Last accessed:  tick {}\n"
                  "  Safe to delete: {}\n"
                  "  isPow2:         {}\n"
                  "  Alt tile:       {}\n"
                  "\n"
                  "=== NEW IMAGE (requested) ===\n"
                  "  Address:        {:#x}\n"
                  "  Size:           {:#x} bytes\n"
                  "  Format:         {}\n"
                  "  Type:           {}\n"
                  "  Width:          {}\n"
                  "  Height:         {}\n"
                  "  Depth:          {}\n"
                  "  Pitch:          {}\n"
                  "  Mip levels:     {}\n"
                  "  Array layers:   {}\n"
                  "  Samples:        {}\n"
                  "  Tile mode:      {:#x}\n"
                  "  Block size:     {} bits\n"
                  "  Is block-comp:  {}\n"
                  "  Guest size:     {:#x}\n"
                  "  isPow2:         {}\n"
                  "  Alt tile:       {}\n"
                  "\n"
                  "=== COMPARISON ===\n"
                  "  Same format:           {}\n"
                  "  Same type:             {}\n"
                  "  Same tile mode:        {}\n"
                  "  Same block size:       {}\n"
                  "  Same BlockDim:         {}\n"
                  "  Same pitch:            {}\n"
                  "  Same pow2:             {}\n"
                  "  Same alt tile:         {}\n"
                  "  Old resources <= new:  {} (old: {}, new: {})\n"
                  "  Old size <= new size:  {}\n"
                  "  Expected size (calc):  {} bytes\n"
                  "  Size ratio (new/expected): {:.2f}x\n"
                  "  Size ratio (new/old):  {:.2f}x\n"
                  "  Old vs expected diff:  {} bytes ({:+.2f}%)\n"
                  "  New vs expected diff:  {} bytes ({:+.2f}%)\n"
                  "  Merged image ID:       {}\n"
                  "  Binding type:          {}\n"
                  "  Current tick:          {}\n"
                  "  Age (ticks since last access): {}",

                  // Old image details
                  cache_image.info.guest_address, cache_image.info.guest_size,
                  vk::to_string(cache_image.info.pixel_format),
                  static_cast<int>(cache_image.info.type), cache_image.info.size.width,
                  cache_image.info.size.height, cache_image.info.size.depth, cache_image.info.pitch,
                  cache_image.info.resources.levels, cache_image.info.resources.layers,
                  cache_image.info.num_samples, static_cast<u32>(cache_image.info.tile_mode),
                  cache_image.info.num_bits, +cache_image.info.props.is_block,
                  cache_image.info.guest_size, cache_image.tick_accessed_last, safe_to_delete,
                  bool(cache_image.info.props.is_pow2), cache_image.info.alt_tile,

                  // New image details
                  image_info.guest_address, image_info.guest_size,
                  vk::to_string(image_info.pixel_format), static_cast<int>(image_info.type),
                  image_info.size.width, image_info.size.height, image_info.size.depth,
                  image_info.pitch, image_info.resources.levels, image_info.resources.layers,
                  image_info.num_samples, static_cast<u32>(image_info.tile_mode),
                  image_info.num_bits, image_info.props.is_block, image_info.guest_size,
                  bool(image_info.props.is_pow2), image_info.alt_tile,

                  // Comparison
                  (image_info.pixel_format == cache_image.info.pixel_format),
                  (image_info.type == cache_image.info.type),
                  (image_info.tile_mode == cache_image.info.tile_mode),
                  (image_info.num_bits == cache_image.info.num_bits),
                  (image_info.BlockDim() == cache_image.info.BlockDim()),
                  (image_info.pitch == cache_image.info.pitch),
                  (image_info.props.is_pow2 == cache_image.info.props.is_pow2),
                  (image_info.alt_tile == cache_image.info.alt_tile),
                  (cache_image.info.resources <= image_info.resources),
                  cache_image.info.resources.levels, image_info.resources.levels,
                  (cache_image.info.guest_size <= image_info.guest_size), expected_size,

                  // Size ratios
                  static_cast<double>(image_info.guest_size) / expected_size,
                  static_cast<double>(image_info.guest_size) / cache_image.info.guest_size,

                  // Difference between actual and expected sizes with percentages
                  static_cast<s64>(cache_image.info.guest_size) - static_cast<s64>(expected_size),
                  (static_cast<double>(cache_image.info.guest_size) / expected_size - 1.0) * 100.0,

                  static_cast<s64>(image_info.guest_size) - static_cast<s64>(expected_size),
                  (static_cast<double>(image_info.guest_size) / expected_size - 1.0) * 100.0,

                  merged_image_id.index, static_cast<int>(binding), scheduler.CurrentTick(),
                  scheduler.CurrentTick() - cache_image.tick_accessed_last);

        UNREACHABLE_MSG("Encountered unresolvable image overlap with equal memory address.");
    }

    // Right overlap, the image requested is a possible subresource of the image from cache.
    if (image_info.guest_address > cache_image.info.guest_address) {
        if (auto mip = image_info.MipOf(cache_image.info); mip >= 0) {
            if (auto slice = image_info.SliceOf(cache_image.info, mip); slice >= 0) {
                return {cache_image_id, mip, slice};
            }
        }

        // Image isn't a subresource but a chance overlap.
        if (safe_to_delete) {
            FreeImage(cache_image_id);
        }

        return {{}, -1, -1};
    } else {
        // Left overlap, the image from cache is a possible subresource of the image requested
        if (auto mip = cache_image.info.MipOf(image_info); mip >= 0) {
            if (auto slice = cache_image.info.SliceOf(image_info, mip); slice >= 0) {
                // We have a larger image created and a separate one, representing a subres of it
                // bound as render target. In this case we need to rebind render target.
                if (cache_image.binding.is_target) {
                    cache_image.binding.needs_rebind = 1u;
                    if (merged_image_id) {
                        GetImage(merged_image_id).binding.is_target = 1u;
                    }

                    FreeImage(cache_image_id);
                    return {merged_image_id, -1, -1};
                }

                // We need to have a larger, already allocated image to copy this one into
                if (merged_image_id) {
                    auto& merged_image = slot_images[merged_image_id];
                    runtime.CopyMip(&cache_image, &merged_image, mip, slice);
                    FreeImage(cache_image_id);
                }
            }
        }
    }

    return {merged_image_id, -1, -1};
}

ImageId TextureCache::ExpandImage(const ImageInfo& info, ImageId image_id) {
    const auto new_image_id = slot_images.insert(instance, runtime, slot_image_views, info);
    RegisterImage(new_image_id);

    auto& src_image = slot_images[image_id];
    auto& new_image = slot_images[new_image_id];

    RefreshImage(new_image);
    runtime.CopyImage(&src_image, &new_image);

    if (src_image.binding.is_bound || src_image.binding.is_target) {
        src_image.binding.needs_rebind = 1u;
    }

    FreeImage(image_id);
    TrackImage(new_image_id);
    return new_image_id;
}

ImageId TextureCache::FindImage(ImageDesc& desc, bool exact_fmt) {
    const auto& info = desc.info;
    ASSERT(info.guest_address != 0);
    const bool storage_requested = desc.type == BindingType::Storage;

    std::scoped_lock lock{mutex};

    // Address/extent/format do not uniquely identify the host image. GoW III
    // reuses VRAM surfaces with different pitch, tiling and sample layouts.
    // Reusing a view backed by the previous layout produces scrambled texels.
    const auto same_layout = [](const ImageInfo& a, const ImageInfo& b) {
        return a.pitch == b.pitch && a.tile_mode == b.tile_mode &&
               a.array_mode == b.array_mode && a.num_samples == b.num_samples &&
               a.num_bits == b.num_bits && a.bank_swizzle == b.bank_swizzle &&
               a.alt_tile == b.alt_tile && a.resources == b.resources &&
               a.props.is_pow2 == b.props.is_pow2 &&
               a.props.is_block == b.props.is_block;
    };

    u64 key_hash = info.guest_address ^ info.guest_size << 17 ^ u64(info.pixel_format) << 40 ^
                   u64(info.size.width) << 24 ^ info.size.height ^ u64(desc.type) << 58 ^
                   u64(exact_fmt) << 63 ^ u64(desc.needs_native) << 62;
    key_hash = (key_hash ^ key_hash >> 33) * 0xFF51AFD7ED558CCDull;
    key_hash = (key_hash ^ key_hash >> 33) * 0xC4CEB9FE1A85EC53ull;
    key_hash ^= key_hash >> 33;
    auto& cached = find_image_cache[key_hash % find_image_cache.size()];
    // An exact match stays valid while that image is registered with the same description;
    // resolved overlaps (views into other images) only until any image registration changes.
    // Exact descriptor equality does not prove a recycled slot's lifetime.
    const bool cached_live = IsLiveImage(cached.image_id, cached.image_uid) &&
        True(slot_images[cached.image_id].flags & ImageFlagBits::Registered);
    const auto still_exact = [&] {
        if (!cached_live || cached.view_mip >= 0 || cached.view_slice >= 0) {
            return false;
        }
        const Image& image = slot_images[cached.image_id];
        return True(image.flags & ImageFlagBits::Registered) &&
               image.info.guest_address == info.guest_address &&
               image.info.guest_size == info.guest_size && image.info.size == info.size &&
               image.info.pixel_format == info.pixel_format &&
               same_layout(image.info, info);
    };
    if (cached_live &&
        (cached.generation == registry_generation.load(std::memory_order_relaxed) || still_exact()) &&
        cached.address == info.guest_address &&
        cached.size == info.guest_size && cached.extent == info.size &&
        cached.format == info.pixel_format && cached.type == info.type &&
        cached.exact_fmt == exact_fmt && cached.binding == desc.type &&
        cached.needs_native == desc.needs_native && cached.levels == info.resources.levels && cached.layers == info.resources.layers &&
        cached.pitch == info.pitch && cached.tile_mode == u32(info.tile_mode) &&
        cached.array_mode == u32(info.array_mode) &&
        cached.num_samples == info.num_samples && cached.num_bits == info.num_bits &&
        cached.bank_swizzle == info.bank_swizzle && cached.alt_tile == info.alt_tile &&
        cached.is_pow2 == bool(info.props.is_pow2) &&
        cached.is_block == bool(info.props.is_block) &&
        // An image originally allocated for an AFBC-eligible render target
        // cannot be bound as a storage descriptor. Reject this cached hit
        // and upgrade through the existing preserve-pixels path below.
        (!storage_requested ||
            (cached.image_id &&
             bool(slot_images[cached.image_id].usage_flags &
                  vk::ImageUsageFlagBits::eStorage))) &&
        !Gow3Toggle::Disabled(Gow3Toggle::FindImageCache)) {
        Image& image = slot_images[cached.image_id];
        image.tick_accessed_last = scheduler.CurrentTick();
        TouchImage(image);
        if (info.pixel_format == vk::Format::eR32G32B32A32Uint)
            ++wide_alias_reuses;
        if (cached.view_mip > 0) {
            desc.view_info.range.base.level = cached.view_mip;
        }
        if (cached.view_slice > 0) {
            desc.view_info.range.base.layer = cached.view_slice;
        }
        return cached.image_id;
    }

    ImageIds image_ids;
    ForEachImageInRegion(info.guest_address, info.guest_size,
                         [&](ImageId image_id, Image& image) { image_ids.push_back(image_id); });

    ImageId image_id{};

    // Check for a perfect match first
    for (const auto& cache_id : image_ids) {
        auto& cache_image = slot_images[cache_id];
        if (cache_image.info.guest_address != info.guest_address) {
            continue;
        }
        if (cache_image.info.guest_size != info.guest_size) {
            continue;
        }
        if (cache_image.info.size != info.size) {
            continue;
        }
        if (!same_layout(cache_image.info, info)) {
            // A differently tiled/pitched resource must go through overlap
            // resolution rather than being selected as an exact backing.
            static u32 layout_rejections = 0;
            if (++layout_rejections <= 12 || layout_rejections % 1000 == 0) {
                std::printf("GOW3_TEXTURE_LAYOUT_REJECT source=port_exact_match_guard "
                            "count=%u address=%#llx pitch=%u->%u tile=%u->%u "
                            "samples=%u->%u cached_format=%s requested_format=%s\n",
                            layout_rejections,
                            static_cast<unsigned long long>(info.guest_address),
                            cache_image.info.pitch, info.pitch,
                            u32(cache_image.info.tile_mode), u32(info.tile_mode),
                            cache_image.info.num_samples, info.num_samples,
                            vk::to_string(cache_image.info.pixel_format).c_str(),
                            vk::to_string(info.pixel_format).c_str());
            }
            continue;
        }
        if (!IsVulkanFormatCompatible(cache_image.info.pixel_format, info.pixel_format) ||
            (cache_image.info.type != info.type && info.size != Extent3D{1, 1, 1})) {
            continue;
        }
        if (exact_fmt && info.pixel_format != cache_image.info.pixel_format) {
            continue;
        }
        image_id = cache_id;
    }

    // gow3 (GOW3_PERF_DIAG): what was cached here, read before overlap resolution may free it.
    const bool diag = Vulkan::WaitDiagnostics::Enabled();
    CreateStat created{info.guest_address, info.size.width, info.size.height, 1, info.pixel_format,
                       desc.type, image_ids.empty() ? "nothing cached" : "overlap unresolved"};
    if (diag && !image_id && !image_ids.empty()) {
        const auto same = std::ranges::find_if(image_ids, [&](ImageId id) {
            return slot_images[id].info.guest_address == info.guest_address;
        });
        const auto& prev = slot_images[same != image_ids.end() ? *same : image_ids.front()].info;
        created.prev_address = prev.guest_address;
        created.prev_width = prev.size.width;
        created.prev_height = prev.size.height;
        created.prev_format = prev.pixel_format;
        created.overlaps = static_cast<u32>(image_ids.size());
        created.prev_pitch = prev.pitch;
        created.prev_tile = static_cast<u32>(prev.tile_mode);
    }
    created.pitch = info.pitch;
    created.needs_native = desc.needs_native;
    created.tile = static_cast<u32>(info.tile_mode);

    // Try to resolve overlaps (if any)
    int view_mip{-1};
    int view_slice{-1};
    if (!image_id) {
        for (const auto& cache_id : image_ids) {
            // Earlier overlap resolution may unregister an image.
            if (cache_id == image_id || !slot_images.is_allocated(cache_id) ||
                False(slot_images[cache_id].flags & ImageFlagBits::Registered)) continue;
            view_mip = -1;
            view_slice = -1;

            const auto& merged_info = image_id ? slot_images[image_id].info : info;
            auto [overlap_image_id, overlap_view_mip, overlap_view_slice] =
                ResolveOverlap(merged_info, desc.type, cache_id, image_id, desc.needs_native);
            if (overlap_image_id) {
                image_id = overlap_image_id;
                view_mip = overlap_view_mip;
                view_slice = overlap_view_slice;
            }
        }
    }

    if (image_id) {
        Image& image_resolved = slot_images[image_id];
        if (exact_fmt && info.pixel_format != image_resolved.info.pixel_format) {
            // Cannot reuse this image as we need the exact requested format.
            image_id = {};
            created.reason = "exact format";
        } else if (image_resolved.info.resources < info.resources) {
            // The image was clearly picked up wrong.
            FreeImage(image_id);
            image_id = {};
            LOG_WARNING(Render_Vulkan, "Image overlap resolve failed");
            created.reason = "fewer resources";
        }
    }
    // Mali/PanVK: an earlier render-target-only allocation can use AFBC.
    // If the guest later binds the same image to imageStore, the Vulkan
    // STORAGE usage is mandatory. Recreate that image with STORAGE and copy
    // its current GPU pixels, rather than reading/writing an illegal image.
    // This is the same ExpandImage path used for resource growth.
    if (image_id && storage_requested &&
        !(slot_images[image_id].usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        auto upgraded = slot_images[image_id].info;
        upgraded.props.needs_storage = 1;
        Vulkan::MaliPerfStats::CountAfbcStorageUpgrade();
        image_id = ExpandImage(upgraded, image_id);
    }

    // Count actual live wide-image reuse, independently of allocations from
    // the retired Vulkan pool. Never equate distinct guest addresses.
    if (image_id && info.pixel_format == vk::Format::eR32G32B32A32Uint) {
        const auto count = ++wide_alias_reuses;
        if (count <= 8 || (count & 1023u) == 0)
            std::printf("GOW3_WIDE_ALIAS_REUSE count=%llu address=%llx registered_wide_bytes=%llu\n",
                (unsigned long long)count, (unsigned long long)info.guest_address,
                (unsigned long long)registered_wide_bytes);
    }
    // Create and register a new image
    if (!image_id) {
        static u32 wide_alias_creates = 0;
        const bool wide_alias = !image_ids.empty() &&
            info.pixel_format == vk::Format::eR32G32B32A32Uint &&
            instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
        const bool trace_wide = wide_alias && (++wide_alias_creates <= 12 ||
                                                wide_alias_creates % 512 == 0);
        if (trace_wide)
            std::printf("GOW3_WIDE_ALIAS_CREATE_BEGIN addr=%llx extent=%ux%ux%u guest_bytes=%llu cache_bytes=%llu registered_guest_bytes=%llu registered_wide_bytes=%llu tick=%llu\n",
                (unsigned long long)info.guest_address, info.size.width, info.size.height,
                info.size.depth, (unsigned long long)info.guest_size,
                (unsigned long long)total_used_memory, (unsigned long long)registered_guest_bytes,
                (unsigned long long)registered_wide_bytes, (unsigned long long)scheduler.CurrentTick());
        image_id = slot_images.insert(instance, runtime, slot_image_views, info);
        RegisterImage(image_id);
        if (trace_wide)
            std::printf("GOW3_WIDE_ALIAS_CREATE_END addr=%llx uid=%llu tick=%llu\n",
                (unsigned long long)info.guest_address,
                (unsigned long long)slot_images[image_id].image_uid,
                (unsigned long long)scheduler.CurrentTick());
        if (diag) {
            ++images_created;
            const auto same = [&](const CreateStat& s) {
                return s.address == created.address && s.width == created.width &&
                       s.height == created.height && s.format == created.format &&
                       s.binding == created.binding;
            };
            auto slot = std::ranges::find_if(create_stats, same);
            if (slot != create_stats.end()) {
                created.count = slot->count + 1;
            } else {
                // A free slot, else the least seen one.
                slot = std::ranges::min_element(create_stats, {}, &CreateStat::count);
            }
            *slot = created;
        }
    }

    Image& image = slot_images[image_id];
    image.tick_accessed_last = scheduler.CurrentTick();
    TouchImage(image);

    // If the image requested is a subresource of the image from cache record its location.
    if (view_mip > 0) {
        desc.view_info.range.base.level = view_mip;
    }
    if (view_slice > 0) {
        desc.view_info.range.base.layer = view_slice;
    }

    cached = FindImageCacheEntry{
        .address = info.guest_address,
        .size = info.guest_size,
        .extent = info.size,
        .format = info.pixel_format,
        .type = info.type,
        .exact_fmt = exact_fmt,
        .binding = desc.type,
        .needs_native = desc.needs_native,
        .levels = info.resources.levels,
        .layers = info.resources.layers,
        .pitch = info.pitch,
        .tile_mode = u32(info.tile_mode),
        .array_mode = u32(info.array_mode),
        .num_samples = info.num_samples,
        .num_bits = info.num_bits,
        .bank_swizzle = info.bank_swizzle,
        .alt_tile = info.alt_tile,
        .is_pow2 = bool(info.props.is_pow2),
        .is_block = bool(info.props.is_block),
        .generation = registry_generation.load(std::memory_order_relaxed),
        .image_id = image_id,
        .image_uid = image.image_uid,
        .view_mip = view_mip,
        .view_slice = view_slice,
    };
    return image_id;
}

ImageId TextureCache::FindImageFromRange(VAddr address, size_t size, bool ensure_valid) {
    ImageIds image_ids;
    // An exact guest-base match must appear in the first tracked page.
    // Visiting every page of a multi-MiB transfer scans unrelated images
    // repeatedly; the full requested size is still used to match candidates.
    // Ported from the universal TLOU texture cache; valid for all backends.
    ForEachImageInRegion(address, 1, [&](ImageId image_id, Image& image) {
        if (image.info.guest_address != address) {
            return;
        }
        if (ensure_valid && !image.SafeToDownload()) {
            return;
        }
        image_ids.push_back(image_id);
    });
    if (image_ids.size() == 1) {
        // Sometimes image size might not exactly match with requested buffer size
        // If we only found 1 candidate image use it without too many questions.
        return image_ids.back();
    }
    if (!image_ids.empty()) {
        // When several guest aliases have the same address and byte size,
        // use the newest GPU writer rather than an arbitrary earlier image.
        ImageId newest{};
        for (s32 i = 0; i < image_ids.size(); ++i) {
            Image& image = slot_images[image_ids[i]];
            if (image.info.guest_size == size &&
                (!newest || image.alias_generation > slot_images[newest].alias_generation)) {
                newest = image_ids[i];
            }
        }
        if (newest) {
            return newest;
        }
        LOG_WARNING(Render_Vulkan,
                    "Failed to find exact image match for copy addr={:#x}, size={:#x}", address,
                    size);
    }
    return {};
}

ImageView& TextureCache::FindTexture(ImageId image_id, const ImageDesc& desc, ViewMemo* memo,
                                     bool refresh) {
    Image& image = slot_images[image_id];
    if (desc.type == BindingType::Storage) {
        image.flags |= ImageFlagBits::GpuModified;
        if (readback_linear_images && (!image.info.props.is_tiled || image.info.size.width <= 8) &&
            image.info.guest_address != 0) {
            std::unique_lock lk{download_images_mutex};
            download_images.emplace(image_id);
        }
    }
    if (refresh) {
        UpdateImage(image_id);
    }
    if (desc.type == BindingType::Storage) {
        PublishAliasWrite(image_id);
    }
    if (memo && !Gow3Toggle::Disabled(Gow3Toggle::TextureViewMemo)) {
        if (memo->image_id == image_id && memo->backing == image.backing && memo->view_id) {
            return slot_image_views[memo->view_id];
        }
        ImageView& view = image.FindView(desc.view_info);
        const auto& ids = image.backing->image_view_ids;
        const u32 last = image.backing->last_view;
        memo->image_id = image_id;
        memo->backing = image.backing;
        memo->view_id = last < ids.size() && &slot_image_views[ids[last]] == &view ? ids[last]
                                                                                    : ids.back();
        return view;
    }
    return image.FindView(desc.view_info);
}

ImageView& TextureCache::FindRenderTarget(ImageId image_id, const ImageDesc& desc) {
    Image& image = slot_images[image_id];
    image.flags |= ImageFlagBits::GpuModified;
    if (readback_linear_images && (!image.info.props.is_tiled || image.info.size.width <= 8)) {
        std::unique_lock lk{download_images_mutex};
        download_images.emplace(image_id);
    }
    image.usage.render_target = 1u;
    UpdateImage(image_id);
    PublishAliasWrite(image_id);

    // Register meta data for this color buffer
    if (desc.info.meta_info.cmask_addr) {
        surface_metas.emplace(desc.info.meta_info.cmask_addr,
                              MetaDataInfo{.type = MetaType::CMask});
        image.info.meta_info.cmask_addr = desc.info.meta_info.cmask_addr;
    }

    if (desc.info.meta_info.fmask_addr) {
        surface_metas.emplace(desc.info.meta_info.fmask_addr,
                              MetaDataInfo{.type = MetaType::FMask});
        image.info.meta_info.fmask_addr = desc.info.meta_info.fmask_addr;
    }

    return image.FindView(desc.view_info, false);
}

ImageView& TextureCache::FindDepthTarget(ImageId image_id, const ImageDesc& desc) {
    Image& image = slot_images[image_id];
    image.flags |= ImageFlagBits::GpuModified;
    image.usage.depth_target = 1u;
    UpdateImage(image_id);
    // GoW III GSR2 compares this write generation at scene capture and the
    // actual VideoOut flip. Color targets already publish writes, but depth
    // targets previously did not; a rewritten depth surface could therefore
    // pass the camera/depth history guard with identical UID and generation.
    // Keep this isolated to the experimental direct-VideoOut path and only
    // depth-writing binds; do not invalidate history on read-only depth use.
    static const bool track_gsr2_depth_writes =
        std::getenv("GOW3_ANDROID_PORT") != nullptr &&
        std::getenv("GOW3_GSR2_DIRECT_VIDEOOUT") != nullptr;
    if (track_gsr2_depth_writes && desc.depth_write) {
        PublishAliasWrite(image_id);
    }

    // Register meta data for this depth buffer
    if (desc.info.meta_info.htile_addr) {
        surface_metas.emplace(desc.info.meta_info.htile_addr,
                              MetaDataInfo{.type = MetaType::HTile,
                                           .clear_mask = image.info.meta_info.htile_clear_mask});
        image.info.meta_info.htile_addr = desc.info.meta_info.htile_addr;
    }

    // If there is a stencil attachment, link depth and stencil.
    if (desc.info.stencil_addr != 0) {
        ImageId stencil_id{};
        ForEachImageInRegion(desc.info.stencil_addr, desc.info.stencil_size,
                             [&](ImageId image_id, Image& image) {
                                 if (image.info.guest_address == desc.info.stencil_addr) {
                                     stencil_id = image_id;
                                 }
                             });
        if (!stencil_id) {
            ImageInfo info{};
            info.guest_address = desc.info.stencil_addr;
            info.guest_size = desc.info.stencil_size;
            info.size = desc.info.size;
            stencil_id = slot_images.insert(instance, runtime, slot_image_views, info);
            RegisterImage(stencil_id);
        }
        Image& stencil_image = slot_images[stencil_id];
        TouchImage(stencil_image);
        // A newly allocated stencil image can grow SlotVector and move the
        // depth image held by 'image' above. Access it by ID after insertion.
        stencil_image.AssociateDepth(image_id, slot_images[image_id].image_uid);
    }

    // The depth image might have moved during stencil registration too.
    return slot_images[image_id].FindView(desc.view_info, false);
}

void TextureCache::RefreshImage(Image& image) {
    if (False(image.flags & ImageFlagBits::Dirty) || image.info.num_samples > 1) {
        return;
    }
    const bool maybe_cpu_dirty = True(image.flags & ImageFlagBits::MaybeCpuDirty) &&
                                 False(image.flags & ImageFlagBits::CpuDirty);
    const bool is_gpu_modified = True(image.flags & ImageFlagBits::GpuModified);
    const bool is_gpu_dirty = True(image.flags & ImageFlagBits::GpuDirty);
    // Guest VA hashing can fault on a protected page. The normal Mali
    // upload uses ObtainBufferForImage, which resolves the actual bytes
    // through the backing view before handing them to host copy workers.
    if (!mali_exact_readback_ranges || maybe_cpu_dirty || (is_gpu_modified && !is_gpu_dirty)) {
        ResolveReadbacks(image.info.guest_address, image.info.guest_size, true,
                         ReadbackSource::ImageRefresh);
    }
    Gow3Stats::Timer timer{Gow3Stats::t_refresh};

    RENDERER_TRACE;
    TRACE_HINT(fmt::format("{:x}:{:x}", image.info.guest_address, image.info.guest_size));

    if (maybe_cpu_dirty) {
        // MaybeCpuDirty is used only when an image fits inside the single
        // untracked page. Comparing just its first 8x8 texels misses guest
        // writes elsewhere on that same page and incorrectly reuses a stale
        // Vulkan texture. Hash the whole guest allocation (page bounded).
        const auto addr = std::bit_cast<const u8*>(image.info.guest_address);
        const u64 hash = XXH3_64bits(addr, image.info.guest_size);
        if (image.hash == hash) {
            image.flags &= ~ImageFlagBits::MaybeCpuDirty;
            return;
        }
        image.hash = hash;
    }

    const u32 num_layers = image.info.resources.layers;
    const u32 num_mips = image.info.resources.levels;

    u64 recorded_upload_bytes = 0;
    u64 first_upload_byte = image.info.guest_size, last_upload_byte = 0;
    boost::container::small_vector<vk::BufferImageCopy, 14> image_copies;
    for (u32 m = 0; m < num_mips; m++) {
        const u32 width = std::max(image.info.size.width >> m, 1u);
        const u32 height = std::max(image.info.size.height >> m, 1u);
        const u32 depth =
            image.info.props.is_volume ? std::max(image.info.size.depth >> m, 1u) : 1u;
        const auto [mip_size, mip_pitch, mip_height, mip_offset] = image.info.mips_layout[m];

        // Protect GPU modified resources from accidental CPU reuploads.
        if (is_gpu_modified && !is_gpu_dirty) {
            const u8* addr = std::bit_cast<u8*>(image.info.guest_address);
            const u64 hash = XXH3_64bits(addr + mip_offset, mip_size);
            if (image.mip_hashes[m] == hash) {
                continue;
            }
            image.mip_hashes[m] = hash;
        }

        const u32 extent_width = mip_pitch ? std::min(mip_pitch, width) : width;
        const u32 extent_height = mip_height ? std::min(mip_height, height) : height;
        recorded_upload_bytes += mip_size;
        first_upload_byte = std::min<u64>(first_upload_byte, mip_offset);
        last_upload_byte = std::max<u64>(last_upload_byte, u64(mip_offset) + mip_size);
        image_copies.push_back({
            .bufferOffset = mip_offset,
            .bufferRowLength = mip_pitch,
            .bufferImageHeight = mip_height,
            .imageSubresource{
                .aspectMask = image.aspect_mask & ~vk::ImageAspectFlagBits::eStencil,
                .mipLevel = m,
                .baseArrayLayer = 0,
                .layerCount = num_layers,
            },
            .imageOffset = {0, 0, 0},
            .imageExtent = {extent_width, extent_height, depth},
        });
    }

    if (image_copies.empty()) {
        image.flags &= ~ImageFlagBits::Dirty;
        return;
    }

    scheduler.EndRendering();

    // For linear images with only a subset of mips changed, do not copy
    // untouched leading/trailing mips into host staging. Tiled images still
    // need the full allocation and original offsets for the detile shader.
    const u64 block_size = vk::blockSize(image.info.pixel_format);
    static const char partial_linear_mode = [] {
        const char* opt = std::getenv("GOW3_MALI_PARTIAL_LINEAR_UPLOAD");
        return opt ? opt[0] : '0';
    }();
    const bool partial_linear_enabled = partial_linear_mode == '1' || partial_linear_mode == '2';
    // Beta 3 only trims the suffix. For the default Mali path keep every
    // buffer offset intact and require a single-layer linear color upload
    // with an identical guest/host texel footprint.
    const bool beta_linear_prefix = first_upload_byte == 0 &&
        !image.info.props.is_depth && !image.info.props.is_block &&
        !image.info.props.is_volume && num_layers == 1 && image.info.num_samples == 1 &&
        block_size * 8 == image.info.num_bits;
    const bool partial_linear_upload = partial_linear_enabled && mali_exact_readback_ranges &&
        !image.info.props.is_tiled && !image.transcoded_snorm2101010 &&
        !image.transcoded_bc_to_etc2 && block_size &&
        (partial_linear_mode == '1' || beta_linear_prefix) &&
        first_upload_byte % std::max<u64>(4, block_size) == 0 &&
        last_upload_byte <= image.info.guest_size && last_upload_byte > first_upload_byte &&
        last_upload_byte - first_upload_byte < image.info.guest_size;
    const u64 source_begin = partial_linear_upload ? first_upload_byte : 0;
    const u32 source_size = partial_linear_upload ? u32(last_upload_byte - first_upload_byte)
                                                   : image.info.guest_size;
    const auto [in_buffer, in_offset] =
        buffer_cache.ObtainBufferForImage(image.info.guest_address + source_begin, source_size);
    const auto [buffer, offset] = tile_manager.DetileImage(in_buffer, in_offset, image.info);
    for (auto& copy : image_copies) {
        copy.bufferOffset = copy.bufferOffset - source_begin + offset;
    }
    if (partial_linear_upload) {
        static u64 saved = 0, uploads = 0;
        saved += image.info.guest_size - source_size;
        if (++uploads <= 4 || (uploads & 255u) == 0)
            std::printf("GOW3_MALI_LINEAR_MIP_UPLOAD count=%llu saved_mib=%.2f\n",
                        (unsigned long long)uploads, saved / 1048576.0);
    }

    runtime.UploadImage(&image, buffer, image_copies);
    Gow3Stats::image_upload_bytes.fetch_add(recorded_upload_bytes, std::memory_order_relaxed);

}

void TextureCache::MaybeSubmitTextureBatch() {
    static const u64 budget = [] {
        const char* value = std::getenv("GOW3_MALI_TEXTURE_BATCH_MIB");
        const char* pipe = std::getenv("GOW3_DRAW_PIPE");
        if (!value || (pipe && pipe[0] == '1')) return u64{0};
        const auto mib = std::strtoull(value, nullptr, 10);
        return mib >= 8 && mib <= 128 ? u64{mib} * 1024 * 1024 : u64{0};
    }();
    if (!budget) return;
    const u64 tick = scheduler.CurrentTick();
    if (mali_batch_tick != tick) {
        mali_batch_tick = tick;
        mali_batch_commands = 0;
    }
    ++mali_batch_commands;
    const u64 upload_bytes = runtime.CurrentUploadBatchBytes();
    // Bound long command buffers at the same safe boundary as upload batches.
    // Opt out with 0; this is a workload cap, not a timeout or a GPU wait.
    static const u64 command_budget = [] {
        const char* value = std::getenv("GOW3_MALI_COMMAND_BATCH_LIMIT");
        if (!value) return u64{1024};
        const auto n = std::strtoull(value, nullptr, 10);
        return n >= 128 && n <= 4096 ? u64{n} : u64{0};
    }();
    const bool command_limit = mali_exact_readback_ranges && command_budget &&
        mali_batch_commands >= command_budget;
    // Prefer a completed natural pass boundary near the cap, without extending it.
    const bool natural_boundary = mali_exact_readback_ranges && command_budget &&
        !scheduler.IsRendering() && mali_batch_commands >= command_budget - 64;
    if (upload_bytes < budget && !command_limit && !natural_boundary) return;
    if (command_limit || natural_boundary) {
        static u64 command_batches = 0;
        if (++command_batches <= 8 || (command_batches & 63u) == 0)
            std::printf("GOW3_MALI_COMMAND_BATCH submit=%llu tick=%llu commands=%llu\n",
                        (unsigned long long)command_batches, (unsigned long long)tick,
                        (unsigned long long)mali_batch_commands);
    }
    // Only at a completed guest draw/dispatch, with bindings reset and
    // predication/query recording closed. Preserve order and all uploads.
    // The existing bounded-submit throttle prevents an unbounded GPU queue.
    static u64 batches = 0;
    if (++batches <= 8 || (batches & 63u) == 0)
        std::printf("GOW3_MALI_TEXTURE_BATCH submit=%llu tick=%llu upload_mib=%.2f\n",
                    (unsigned long long)batches, (unsigned long long)scheduler.CurrentTick(),
                    upload_bytes / 1048576.0);
    runtime.ResetUploadBatchBytes();
    mali_batch_commands = 0;
    Vulkan::SubmitInfo info{};
    info.diagnostic_upload_bytes = upload_bytes;
    scheduler.Flush(info);
}

vk::Sampler TextureCache::GetSampler(const AmdGpu::Sampler& sampler,
                                     AmdGpu::BorderColorBuffer border_color_base,
                                     const bool is_depth, float extra_lod_bias) {
    // Compare and plain uses of one S# need separate samplers; so do extra LOD biases.
    const u32 bias_bits = std::bit_cast<u32>(extra_lod_bias);
    const u64 hash = HashCombine(HashCombine(XXH3_64bits(&sampler, sizeof(sampler)), is_depth),
                                 u64(bias_bits));

    std::scoped_lock lock{samplers_mutex};
    // Custom border colors read guest memory during sampler creation.
    auto* memo = mali_sampler_memo_enabled &&
                         sampler.border_color_type.Value() != AmdGpu::BorderColor::Custom
                     ? &sampler_memo[hash % sampler_memo.size()]
                     : nullptr;
    if (memo && memo->handle && memo->hash == hash && memo->depth == is_depth &&
        memo->lod_bias_bits == bias_bits && memo->descriptor == sampler) {
        if (memo->tick != gc_tick) {
            sampler_lru_cache.Touch(memo->lru_id, gc_tick);
            memo->tick = gc_tick;
        }
        return memo->handle;
    }

    const auto [it, new_sampler] = samplers.try_emplace(hash, instance, sampler, border_color_base,
                                                        is_depth, extra_lod_bias);
    if (new_sampler) {
        it.value().lru_id = sampler_lru_cache.Insert(hash, gc_tick);
    } else {
        sampler_lru_cache.Touch(it->second.lru_id, gc_tick);
    }

    const auto handle = it->second.Handle();
    if (memo)
        *memo = {sampler, hash, gc_tick, it->second.lru_id, handle, bias_bits, is_depth};
    return handle;
}

void TextureCache::RegisterImage(ImageId image_id) {
    Gow3Stats::images_registered.fetch_add(1, std::memory_order_relaxed);
    Image& image = slot_images[image_id];
    ASSERT_MSG(False(image.flags & ImageFlagBits::Registered),
               "Trying to register an already registered image");
    image.flags |= ImageFlagBits::Registered;
    ++registry_generation;
    const u64 registered_bytes = Common::AlignUp(image.info.guest_size, 1024);
    total_used_memory += registered_bytes;
    registered_guest_bytes += registered_bytes;
    if (image.info.pixel_format == vk::Format::eR32G32B32A32Uint)
        registered_wide_bytes += registered_bytes;
    image.lru_id = lru_cache.Insert(image_id, gc_tick);
    image.lru_touched_tick = gc_tick;

    AliasState* state{};
    u32 aliases{};
    bool inserted{};
    ForEachAlias(image, [&](ImageId candidate_id, Image& candidate) {
        if (!state) {
            auto result = alias_states.try_emplace(image.info.guest_address);
            state = std::addressof(result.first.value());
            inserted = result.second;
        }
        ++aliases;
        candidate.flags |= ImageFlagBits::Aliased;
        if (!IsLiveImage(state->backing, state->backing_uid) ||
            slot_images[state->backing].alias_generation < candidate.alias_generation) {
            state->backing = candidate_id, state->backing_uid = candidate.image_uid;
        }
    });
    if (state) {
        image.flags |= ImageFlagBits::Aliased;
        state->members = inserted ? aliases + 1 : state->members + 1;
    }

    ForEachPage(image.info.guest_address, image.info.guest_size,
                [this, image_id](u64 page) { page_table[page].push_back(image_id); });
}

void TextureCache::UnregisterImage(ImageId image_id) {
    Image& image = slot_images[image_id];
    ASSERT_MSG(True(image.flags & ImageFlagBits::Registered),
               "Trying to unregister an already unregistered image");
    image.flags &= ~ImageFlagBits::Registered;
    ++registry_generation;
    lru_cache.Free(image.lru_id);
    const u64 registered_bytes = Common::AlignUp(image.info.guest_size, 1024);
    total_used_memory = total_used_memory >= registered_bytes ? total_used_memory - registered_bytes : 0;
    ASSERT(registered_guest_bytes >= registered_bytes);
    registered_guest_bytes -= registered_bytes;
    if (image.info.pixel_format == vk::Format::eR32G32B32A32Uint) {
        ASSERT(registered_wide_bytes >= registered_bytes);
        registered_wide_bytes -= registered_bytes;
    }
    ForEachPage(image.info.guest_address, image.info.guest_size, [this, image_id](u64 page) {
        const auto page_it = page_table.find(page);
        if (page_it == nullptr) {
            UNREACHABLE_MSG("Unregistering unregistered page=0x{:x}", page << PageShift);
            return;
        }
        auto& image_ids = *page_it;
        const auto vector_it = std::ranges::find(image_ids, image_id);
        if (vector_it == image_ids.end()) {
            ASSERT_MSG(false, "Unregistering unregistered image in page=0x{:x}", page << PageShift);
            return;
        }
        image_ids.erase(vector_it);
    });
}

void TextureCache::TrackImage(ImageId image_id) {
    auto& image = slot_images[image_id];
    if (!(image.flags & ImageFlagBits::Registered)) {
        return;
    }
    const auto image_begin = image.info.guest_address;
    const auto image_end = image.info.guest_address + image.info.guest_size;
    if (image_begin == image.track_addr && image_end == image.track_addr_end) {
        return;
    }

    if (!image.IsTracked()) {
        // Re-track the whole image
        image.track_addr = image_begin;
        image.track_addr_end = image_end;
        tracker.UpdatePageWatchers<1>(image_begin, image.info.guest_size);
    } else {
        if (image_begin < image.track_addr) {
            TrackImageHead(image_id);
        }
        if (image.track_addr_end < image_end) {
            TrackImageTail(image_id);
        }
    }
}

void TextureCache::TrackImageHead(ImageId image_id) {
    auto& image = slot_images[image_id];
    if (!(image.flags & ImageFlagBits::Registered)) {
        return;
    }
    const auto image_begin = image.info.guest_address;
    if (image_begin == image.track_addr) {
        return;
    }
    ASSERT(image.track_addr != 0 && image_begin < image.track_addr);
    const auto size = image.track_addr - image_begin;
    image.track_addr = image_begin;
    tracker.UpdatePageWatchers<1>(image_begin, size);
}

void TextureCache::TrackImageTail(ImageId image_id) {
    auto& image = slot_images[image_id];
    if (!(image.flags & ImageFlagBits::Registered)) {
        return;
    }
    const auto image_end = image.info.guest_address + image.info.guest_size;
    if (image_end == image.track_addr_end) {
        return;
    }
    ASSERT(image.track_addr_end != 0 && image.track_addr_end < image_end);
    const auto addr = image.track_addr_end;
    const auto size = image_end - image.track_addr_end;
    image.track_addr_end = image_end;
    tracker.UpdatePageWatchers<1>(addr, size);
}

void TextureCache::UntrackImage(ImageId image_id) {
    auto& image = slot_images[image_id];
    if (!image.IsTracked()) {
        return;
    }
    const auto addr = image.track_addr;
    const auto size = image.track_addr_end - image.track_addr;
    image.track_addr = 0;
    image.track_addr_end = 0;
    if (size != 0) {
        tracker.UpdatePageWatchers<false>(addr, size);
    }
}

void TextureCache::UntrackImageHead(ImageId image_id) {
    auto& image = slot_images[image_id];
    const auto image_begin = image.info.guest_address;
    if (!image.IsTracked() || image_begin < image.track_addr) {
        return;
    }
    const auto addr = tracker.GetNextPageAddr(image_begin);
    const auto size = addr - image_begin;
    image.track_addr = addr;
    if (image.track_addr == image.track_addr_end) {
        // This image spans only 2 pages and both are modified,
        // but the image itself was not directly affected.
        // Cehck its hash later.
        MarkAsMaybeDirty(image_id, image);
    }
    tracker.UpdatePageWatchers<false>(image_begin, size);
}

void TextureCache::UntrackImageTail(ImageId image_id) {
    auto& image = slot_images[image_id];
    const auto image_end = image.info.guest_address + image.info.guest_size;
    if (!image.IsTracked() || image.track_addr_end < image_end) {
        return;
    }
    ASSERT(image.track_addr_end != 0);
    const auto addr = tracker.GetPageAddr(image_end);
    const auto size = image_end - addr;
    image.track_addr_end = addr;
    if (image.track_addr == image.track_addr_end) {
        // This image spans only 2 pages and both are modified,
        // but the image itself was not directly affected.
        // Cehck its hash later.
        MarkAsMaybeDirty(image_id, image);
    }
    tracker.UpdatePageWatchers<false>(addr, size);
}

void TextureCache::GarbageCollectImages() {
    // Sample GC 1/32 invocations, including early returns with no pressure.
    // This is separate from the existing expensive GOW3_PERF_DIAG mode.
    const Vulkan::MaliPerfStats::Scoped mali_gc_sample{
        Vulkan::MaliPerfStats::Stage::TextureGc, Vulkan::MaliPerfStats::SampleGc()};
    Gow3Stats::Timer gc_timer{Gow3Stats::t_gc};
    static const bool low_memory = [] {
        const char* profile = std::getenv("GOW3_ANDROID_8GB_MEMORY");
        return profile && profile[0] == '1';
    }();
    if (instance.CanReportMemoryUsage()) {
        total_used_memory = instance.GetDeviceMemoryUsage();
        // gow3: on integrated GPUs (Steam Deck) the usage covers system-memory heaps holding
        // much more than images (buffers backing guest memory), and the startup budget left
        // ~1 GB after its 8 GB system reserve: usage stayed above the critical mark, so the
        // collector evicted images used two or three frames ago on every submission and wrote
        // GPU-written ones back. Compare with the driver's current budget instead.
        // GOW3_GC_BUDGET_MB=N: this rule with a fixed budget on any GPU (tests on a desktop).
        static const u64 forced_budget = [] {
            const char* env = std::getenv("GOW3_GC_BUDGET_MB");
            return env ? std::strtoull(env, nullptr, 10) << 20 : 0;
        }();
        if (instance.IsIntegrated() || forced_budget) {
            u64 budget = forced_budget ? forced_budget : instance.GetDeviceMemoryBudgetNow();
            constexpr u64 headroom = 384_MB;
            if (low_memory && !forced_budget && budget > headroom + 512_MB)
                budget -= headroom;
            if (budget != 0) {
                // This is a GC pressure WATERMARK, not a hardware VRAM cap.
                // On integrated Mali, a carefully bounded experiment may
                // retain clean textures longer, avoiding expensive reuploads.
                // Default stays 85% to preserve stable G720/G615 behavior;
                // 86..90% are opt-in. Critical cleanup stays at 95%.
                static const u32 mali_pressure_pct = [] {
                    const char* mali = std::getenv("GOW3_MALI_CPU_PRESENT");
                    const char* env = std::getenv("GOW3_MALI_GC_PRESSURE_PCT");
                    if (!mali || mali[0] != '1' || !env) return 85u;
                    char* end = nullptr;
                    const unsigned long parsed = std::strtoul(env, &end, 10);
                    if (end == env || *end != '\0' || parsed < 85 || parsed > 90)
                        return 85u;
                    return static_cast<u32>(parsed);
                }();
                // Mali: old 70% trigger silently evicted stale (but reusable)
                // images even when no memory pressure was reported, forcing
                // expensive recreation in the game's resource-heavy menu.
                // Retain them until 85% and still clean before 88% pressure,
                // 95% critical, with =70 restoring the prior policy.
                static const u32 mali_trigger_pct = [] {
                    const char* mali = std::getenv("GOW3_MALI_CPU_PRESENT");
                    if (!mali || mali[0] != '1') return 70u;
                    const char* requested = std::getenv("GOW3_MALI_GC_TRIGGER_PCT");
                    if (!requested) return 85u;
                    char* end = nullptr;
                    const unsigned long parsed = std::strtoul(requested, &end, 10);
                    if (end == requested || *end != '\0' ||
                        (parsed != 70 && (parsed < 75 || parsed > 90)))
                        return 85u;
                    return static_cast<u32>(parsed);
                }();
                trigger_gc_memory = budget / 100 * std::min(mali_trigger_pct, mali_pressure_pct);
                pressure_gc_memory = budget / 100 * mali_pressure_pct;
                critical_gc_memory = budget / 100 * 95;
            }
        }
    }
    if (total_used_memory < trigger_gc_memory) {
        return;
    }
    std::scoped_lock lock{mutex};
    // Only Mali's CPU->AHB presentation currently needs this conservative
    // dirty-texture GC policy. Setting GOW3_MALI_GC_CLEAN_FIRST=0 restores
    // the old policy for an immediate visual/performance A/B comparison.
    static const bool mali_clean_first_gc = [] {
        const char* cpu_present = std::getenv("GOW3_MALI_CPU_PRESENT");
        const char* option = std::getenv("GOW3_MALI_GC_CLEAN_FIRST");
        return cpu_present && cpu_present[0] == '1' && (!option || option[0] != '0');
    }();
    bool pressured = false;
    bool aggresive = false;
    bool clean_only = false;
    size_t clean_scan_budget = 0;
    u64 ticks_to_destroy = 0;
    size_t num_deletions = 0;

    const auto configure = [&](bool allow_aggressive) {
        pressured = total_used_memory >= pressure_gc_memory;
        aggresive = allow_aggressive && total_used_memory >= critical_gc_memory;
        ticks_to_destroy = aggresive ? 160 : pressured ? 80 : 16;
        ticks_to_destroy = std::min(ticks_to_destroy, gc_tick);
        num_deletions = aggresive ? 40 : pressured ? 20 : 10;
    };
    // The Bachata-style download scheduling records GPU copies together and
    // waits once, instead of draining the queue for every dirty GC image.
    // GoW3 already batches ProcessDownloadImages(), but ordinary GC still
    // did one scheduler.Finish() per image (26 sync waits / 642 ms on G720).
    // Hold images tracked and alive until their batched readbacks complete;
    // NEVER defer a guest-memory write past FreeImage().
    // Scoped to Mali, opt out with GOW3_MALI_GC_BATCH_DOWNLOAD=0.
    static const bool mali_gc_batch_download = [] {
        const char* mali = std::getenv("GOW3_MALI_CPU_PRESENT");
        const char* option = std::getenv("GOW3_MALI_GC_BATCH_DOWNLOAD");
        return mali && mali[0] == '1' && (!option || option[0] != '0');
    }();
    struct GcPendingWriteback {
        ImageId image_id;
        PendingDownload download;
        VAddr image_address;
        u64 image_end;
    };
    boost::container::small_vector<GcPendingWriteback, 16> gc_pending;
    u64 gc_pending_bytes = 0;
    u64 gc_pending_reclaim = 0;
    constexpr u64 MaxGcBatchBytes = 32ULL * 1024 * 1024;
    constexpr size_t MaxGcBatchImages = 16;
    const auto flush_gc_writebacks = [&] {
        if (gc_pending.empty()) return;
        const bool timing = Vulkan::MaliPerfStats::Enabled();
        const auto start = timing ? Vulkan::MaliPerfStats::Clock::now()
                                  : Vulkan::MaliPerfStats::TimePoint{};
        scheduler.Finish();
        if (timing) {
            Vulkan::MaliPerfStats::Record(Vulkan::MaliPerfStats::Stage::SyncTextureDownload,
                                         start);
        }
        // Preserve GC traversal order and synchronous guest-memory visibility.
        for (const auto& entry : gc_pending) {
            entry.download.staging.Invalidate();
            PublishReadbackRows(entry.download.guest_address, entry.download.staging,
                                entry.download.size, entry.download.row_bytes,
                                entry.download.row_pitch);
            runtime.GetStagingPool().FreeDeferred(entry.download.staging);
            ++gc_downloads;
            ++gc_evictions;
            FreeImage(entry.image_id);
        }
        static u64 batch_waits = 0, batched_images = 0;
        ++batch_waits;
        batched_images += gc_pending.size();
        if (batch_waits <= 4 || (batch_waits & 31u) == 0) {
            std::printf("GOW3_MALI_GC_BATCH downloads=%zu bytes=%llu "
                        "cumulative_downloads=%llu waits=%llu\n",
                        gc_pending.size(), (unsigned long long)gc_pending_bytes,
                        (unsigned long long)batched_images,
                        (unsigned long long)batch_waits);
        }
        gc_pending.clear();
        gc_pending_bytes = 0;
        gc_pending_reclaim = 0;
    };
    const auto clean_up = [&](ImageId image_id) {
        if (num_deletions == 0 || (clean_only && clean_scan_budget == 0)) {
            return true;
        }
        if (clean_only) --clean_scan_budget;
        auto& image = slot_images[image_id];
        const bool download = image.SafeToDownload();
        if (clean_only && (download || image.binding.is_bound || image.binding.is_target ||
            True(image.flags & (ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified))))
            return false;
        const bool tiled = image.info.IsTiled();
        if (tiled && download) {
            // This is a workaround for now. We can't handle non-linear image downloads.
            return false;
        }
        if (download && !pressured) {
            return false;
        }
        // Every dirty-image eviction calls DownloadImageMemory(sync=true),
        // which invokes scheduler.Finish() and stalls ALL GPU submissions.
        // On Mali-G720 this happened 164 times in the provided gameplay log.
        // At ordinary ~85% pressure prefer clean/stale images. Allow dirty
        // writeback above halfway to the 95% critical limit (~90%) and
        // unconditionally during the existing critical/aggressive pass.
        // Never discard modified guest texture contents.
        if (mali_clean_first_gc && download && !aggresive &&
            total_used_memory <
                pressure_gc_memory + (critical_gc_memory - pressure_gc_memory) / 2) {
            ++gc_dirty_deferred;
            return false;
        }
        // ResolveReadbacks and the deletion quota apply only to an image
        // actually being freed. Previously skipped dirty/tiled images used
        // up the deletion quota and triggered avoidable synchronization.
        if (!CanKeepReadbacksOnFree(image)) {
            ResolveReadbacks(image.info.guest_address, image.info.guest_size, true,
                             ReadbackSource::CacheCleanup);
        }
        --num_deletions;
        if (download && mali_gc_batch_download) {
            // Do not change semantics when two GPU images alias the same
            // guest address: finish previous writes before issuing the next
            // copy. For other shapes, overlap checks are bounded to 16 entries.
            const VAddr start = image.info.guest_address;
            const u64 end = start + image.info.guest_size;
            const u64 bytes = ImageDownloadBytes(image.info, mali_exact_readback_ranges);
            bool overlap = false;
            for (const auto& previous : gc_pending) {
                if (start < previous.image_end && previous.image_address < end) {
                    overlap = true;
                    break;
                }
            }
            if (overlap || gc_pending.size() >= MaxGcBatchImages ||
                gc_pending_bytes + bytes > MaxGcBatchBytes) {
                flush_gc_writebacks();
            }
            if (bytes > MaxGcBatchBytes) {
                // A giant single texture must not blow out the temporary
                // staging budget: use the established immediate path.
                DownloadImageMemory(image_id, true);
                ++gc_downloads;
                ++gc_evictions;
                FreeImage(image_id);
            } else if (auto copy = RecordImageDownload(image_id)) {
                gc_pending.push_back({image_id, *copy, start, end});
                gc_pending_bytes += copy->size;
                // GC must stop at its ACTUAL watermark just as in the old
                // immediate-free path.  Delaying FreeImage() without this
                // check would evict too many reusable images in one pass.
                // Same size accounting as UnregisterImage().
                gc_pending_reclaim += Common::AlignUp(image.info.guest_size, 1024);
                if (total_used_memory > pressure_gc_memory &&
                    gc_pending_reclaim >= total_used_memory - pressure_gc_memory) {
                    flush_gc_writebacks();
                }
            } else {
                // SafeToDownload() can be true for a non-GpuModified image.
                ++gc_evictions;
                FreeImage(image_id);
            }
        } else {
            if (download) {
                // Preserve old immediate path on non-Mali and when disabled.
                DownloadImageMemory(image_id, true);
                ++gc_downloads;
            }
            ++gc_evictions;
            FreeImage(image_id);
        }
        if (total_used_memory < critical_gc_memory) {
            if (aggresive) {
                num_deletions >>= 2;
                aggresive = false;
                return false;
            }
            if (pressured && total_used_memory < pressure_gc_memory) {
                num_deletions >>= 1;
                pressured = false;
            }
        }
        return false;
    };

    // 8 GiB: reclaim CPU-authoritative images before dirty writebacks.
    if (low_memory && total_used_memory >= pressure_gc_memory) {
        configure(true);
        clean_only = true;
        clean_scan_budget = 512;
        const u64 min_age = aggresive ? 16 : 32;
        num_deletions = aggresive ? 64 : 24;
        if (gc_tick >= min_age)
            lru_cache.ForEachItemBelow(gc_tick - min_age, clean_up);
        clean_only = false;
        if (total_used_memory < trigger_gc_memory) return;
    }
    // Try to remove anything old enough and not high priority.
    configure(false);
    lru_cache.ForEachItemBelow(gc_tick - ticks_to_destroy, clean_up);
    flush_gc_writebacks();

    if (total_used_memory >= critical_gc_memory) {
        // If we are still over the critical limit, run an aggressive GC
        configure(true);
        lru_cache.ForEachItemBelow(gc_tick - ticks_to_destroy, clean_up);
    }
    flush_gc_writebacks();
    // gow3: evictions under memory pressure, at most every 5 s (GOW3_FRAME_STATS or not).
    // Report previously invisible clean evictions even without pressure.
    if (gc_evictions || pressured || gc_downloads != 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now - gc_report_time >= std::chrono::seconds(5)) {
            std::printf("Texture cache: %s, %llu of %llu MiB (critical %llu): "
                        "%llu images evicted, %llu written back, %llu dirty kept since last report\n",
                        pressured ? "memory pressure" : "routine eviction",
                        (unsigned long long)(total_used_memory >> 20),
                        (unsigned long long)(pressure_gc_memory >> 20),
                        (unsigned long long)(critical_gc_memory >> 20),
                        (unsigned long long)gc_evictions, (unsigned long long)gc_downloads,
                        (unsigned long long)gc_dirty_deferred);
            gc_report_time = now;
            gc_evictions = gc_downloads = gc_dirty_deferred = 0;
        }
    }
}

void TextureCache::GarbageCollectSamplers() {
    std::scoped_lock lock{samplers_mutex};
    total_used_samplers = samplers.size();
    if (total_used_samplers < trigger_gc_samplers) {
        return;
    }
    bool pressured = false;
    bool aggresive = false;
    u64 ticks_to_destroy = 0;
    size_t num_deletions = 0;

    const auto configure = [&](bool allow_aggressive) {
        pressured = total_used_samplers >= pressure_gc_samplers;
        aggresive = allow_aggressive && total_used_samplers >= critical_gc_samplers;
        ticks_to_destroy = aggresive ? 160 : pressured ? 80 : 16;
        ticks_to_destroy = std::min(ticks_to_destroy, gc_tick);
        num_deletions = aggresive ? 40 : pressured ? 20 : 10;
    };
    const auto clean_up = [&](u64 hash) {
        if (num_deletions == 0) {
            return true;
        }
        --num_deletions;
        const size_t lru_id = samplers.at(hash).lru_id;
        auto& memo = sampler_memo[hash % sampler_memo.size()];
        if (memo.handle && memo.hash == hash) memo = {};
        samplers.erase(hash);
        sampler_lru_cache.Free(lru_id);
        return false;
    };

    // Try to remove anything old enough and not high priority.
    configure(false);
    sampler_lru_cache.ForEachItemBelow(gc_tick - ticks_to_destroy, clean_up);

    if (total_used_samplers >= critical_gc_samplers) {
        // If we are still over the critical limit, run an aggressive GC
        configure(true);
        sampler_lru_cache.ForEachItemBelow(gc_tick - ticks_to_destroy, clean_up);
    }
}

void TextureCache::RunGarbageCollector() {
    SCOPE_EXIT {
        ++gc_tick;
    };
    {
        std::scoped_lock lock{mutex};
        ApplyBackingWrites();
    }

    GarbageCollectImages();
    GarbageCollectSamplers();
}

void TextureCache::TouchImage(const Image& image) {
    if (image.lru_touched_tick == gc_tick) {
        return;
    }
    image.lru_touched_tick = gc_tick;
    lru_cache.Touch(image.lru_id, gc_tick);
}

bool TextureCache::CanKeepReadbacksOnFree(const Image& image) const {
    return mali_exact_readback_ranges && deferred_readbacks &&
           False(image.flags & (ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified)) &&
           !image.binding.is_bound && !image.binding.is_target;
}

void TextureCache::FreeImage(ImageId image_id, bool completed_layout_alias) {
    const auto& image = slot_images[image_id];
    const bool keep_readbacks = CanKeepReadbacksOnFree(image);
    if (!keep_readbacks) {
        ResolveReadbacks(image.info.guest_address, image.info.guest_size, true,
                         ReadbackSource::ImageFree);
    }
    UntrackImage(image_id);
    UnregisterImage(image_id);
    if (!keep_readbacks) {
        CancelReadbacks(image.info.guest_address, image.info.guest_size, true);
    }
    // Queued copies own their staging and page watchers independently of
    // this image. A clean cache eviction leaves them available to readers.
    // UnmapMemory explicitly cancels the unmapped bytes before freeing images.
    DeleteImage(image_id, completed_layout_alias);
}

void TextureCache::DeleteImage(ImageId image_id, bool completed_layout_alias) {
    Image& image = slot_images[image_id];
    ASSERT_MSG(!image.IsTracked(), "Image was not untracked");
    ASSERT_MSG(False(image.flags & ImageFlagBits::Registered), "Image was not unregistered");

    const auto alias_it = True(image.flags & ImageFlagBits::Aliased)
                              ? alias_states.find(image.info.guest_address)
                              : alias_states.end();
    if (alias_it != alias_states.end()) {
        AliasState& state = alias_it.value();
        // ponytail: no copy here (DeleteImage also runs on guest threads through UnmapMemory,
        // which must not record commands); the aliases then re-read guest memory.
        if ((state.writer == image_id && state.writer_uid == image.image_uid) ||
            (state.backing == image_id && state.backing_uid == image.image_uid)) {
            state.ResetAuthority();
        }
        if (state.members <= 2) {
            ForEachAlias(image, [](ImageId, Image& candidate) {
                candidate.flags &= ~ImageFlagBits::Aliased;
            });
            alias_states.erase(alias_it);
        } else {
            --state.members;
        }
    }

    // Remove any registered meta areas.
    const auto& meta_info = image.info.meta_info;
    if (meta_info.cmask_addr) {
        surface_metas.erase(meta_info.cmask_addr);
    }
    if (meta_info.fmask_addr) {
        surface_metas.erase(meta_info.fmask_addr);
    }
    if (meta_info.htile_addr) {
        surface_metas.erase(meta_info.htile_addr);
    }

    {
        std::unique_lock lk{download_images_mutex};
        if (download_images.contains(image_id)) {
            download_images.erase(image_id);
        }
    }

    // Reclaim image and any image views it references. The old path always
    // deferred to CurrentTick(), even when this image's LAST submitted GPU
    // use had already completed. During GoW3's BC3/RGBA128 layout switch this
    // can leave eligible BC images unavailable during subsequent allocation
    // bursts. The empty-miss count alone cannot prove this explains every miss.
    auto reclaim = [this, image_id] {
        Image& retired = slot_images[image_id];
        for (auto& backing : retired.backing_images) {
            for (const ImageViewId image_view_id : backing.image_view_ids) {
                slot_image_views.erase(image_view_id);
            }
        }
        slot_images.erase(image_id);
    };
    // Only an explicitly identified, copy-free BC/RGBA layout rejection
    // can use this path. ExpandImage and other free sites may enqueue GPU
    // copies after an image's last-access tick was recorded, so treating
    // every completed old tick as proof of safe destruction was WRONG.
    // The PanVK GPU command thread must be the caller, and the speculative
    // draw pipeline must be off: it could retain unsubmitted references.
    // The regular Vulkan recording worker IS permitted. SubmitExecution
    // always calls SyncRecording() before submitting the command buffer and
    // signaling the matching timeline tick; a confirmed completed image tick
    // therefore also proves that worker's recorded uses have finished.
    // This uses ONLY the already-confirmed completed tick: no additional
    // Vulkan semaphore query, CPU spin, flush, or GPU wait is introduced.
    static const bool mali_eager_completed_retire = [this] {
        const char* on = std::getenv("GOW3_MALI_EAGER_COMPLETED_RETIRE");
        const char* cpu = std::getenv("GOW3_MALI_CPU_PRESENT");
        const char* pipe = std::getenv("GOW3_DRAW_PIPE");
        return cpu && cpu[0] == '1' && (!on || on[0] == '1' || on[0] == '2') &&
               !(pipe && pipe[0] == '1') &&
               instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    }();
    const bool clean_gpu_retired =
        completed_layout_alias && mali_eager_completed_retire && liverpool &&
        std::this_thread::get_id() == liverpool->GetGpuCommandProcessorThread() &&
        (image.info.props.is_block ||
         image.info.pixel_format == vk::Format::eR32G32B32A32Uint) &&
        image.tick_accessed_last != 0 &&
        !image.binding.is_target && !image.binding.is_bound &&
        // A guest-CPU-dirty image is disposable here: FreeImage already
        // untracked/unregistered it and guest RAM remains authoritative.
        // GPU-dirty or GPU-modified images still require deferred retirement.
        False(image.flags & (ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified)) &&
        scheduler.GetWorkSemaphore()->IsFree(image.tick_accessed_last);
    if (clean_gpu_retired) {
        // UniqueImage::~UniqueImage returns the retired BC image to its exact
        // Vulkan-descriptor pool *now*, instead of after another submission.
        // RGBA128 also returns to its exact pool or is destroyed immediately.
        static u64 early_count = 0;
        ++early_count;
        if (early_count <= 4 || (early_count & 127u) == 0) {
            std::printf("GOW3_MALI_EAGER_IMAGE_RETIRE count=%llu completed_tick=%llu\n",
                        (unsigned long long)early_count,
                        (unsigned long long)image.tick_accessed_last);
        }
        reclaim();
        return;
    }
    // Dirty, GPU-modified, still-submitted, async or non-Mali images retain
    // the original deferred destruction path and synchronization guarantees.
    scheduler.DeferOperation(std::move(reclaim));
}

} // namespace VideoCore
