// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/debug.h"
#include "common/elf_info.h"
#include "common/io_file.h"
#include "common/path_util.h"
#include "common/singleton.h"
#include "core/debug_state.h"
#include "core/emulator_settings.h"
#include "sdl_window.h"
#include "video_core/buffer_cache/buffer.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/renderdoc.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_ahb_acquire_wait.h"
#include "gow3_overlay.h"
#include "gow3_settings.h"
#include "gow3_graphics.h"
#include "video_core/renderer_vulkan/vk_temporal_upscaler.h"
#include "video_core/renderer_vulkan/vk_presenter.h"
#include "video_core/renderer_vulkan/vk_mali_visual_trace.h"
#include "video_core/renderer_vulkan/vk_mali_perf_stats.h"
#ifdef __ANDROID__
#include "gow3_lsfg.h"  // zFitness native bloodframe integration
#endif
#include "video_core/renderer_vulkan/vk_warmup_inbox.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/texture_cache/image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <csetjmp>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <span>
#include <sstream>
#include <system_error>
#include <thread>
#include <vector>
#include <vk_mem_alloc.h>
#ifdef MemoryBarrier
#undef MemoryBarrier // gow3: winnt.h macro (through fmt), clashes with vk::MemoryBarrier
#endif

namespace Vulkan {

bool CanBlitToSwapchain(const vk::PhysicalDevice physical_device, vk::Format format) {
    const vk::FormatProperties props{physical_device.getFormatProperties(format)};
    return static_cast<bool>(props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eBlitDst);
}

[[nodiscard]] vk::ImageSubresourceLayers MakeImageSubresourceLayers() {
    return vk::ImageSubresourceLayers{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .mipLevel = 0,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
}

[[nodiscard]] vk::ImageBlit MakeImageBlit(s32 frame_width, s32 frame_height, s32 dst_width,
                                          s32 dst_height, s32 offset_x, s32 offset_y) {
    return vk::ImageBlit{
        .srcSubresource = MakeImageSubresourceLayers(),
        .srcOffsets =
            std::array{
                vk::Offset3D{
                    .x = 0,
                    .y = 0,
                    .z = 0,
                },
                vk::Offset3D{
                    .x = frame_width,
                    .y = frame_height,
                    .z = 1,
                },
            },
        .dstSubresource = MakeImageSubresourceLayers(),
        .dstOffsets =
            std::array{
                vk::Offset3D{
                    .x = offset_x,
                    .y = offset_y,
                    .z = 0,
                },
                vk::Offset3D{
                    .x = offset_x + dst_width,
                    .y = offset_y + dst_height,
                    .z = 1,
                },
            },
    };
}

[[nodiscard]] vk::ImageBlit MakeImageBlitStretch(s32 frame_width, s32 frame_height,
                                                 s32 swapchain_width, s32 swapchain_height) {
    return MakeImageBlit(frame_width, frame_height, swapchain_width, swapchain_height, 0, 0);
}

static vk::Rect2D FitImage(s32 frame_width, s32 frame_height, s32 swapchain_width,
                           s32 swapchain_height) {
    float frame_aspect = static_cast<float>(frame_width) / frame_height;
    float swapchain_aspect = static_cast<float>(swapchain_width) / swapchain_height;

    u32 dst_width = swapchain_width;
    u32 dst_height = swapchain_height;

    if (frame_aspect > swapchain_aspect) {
        dst_height = static_cast<s32>(swapchain_width / frame_aspect);
    } else {
        dst_width = static_cast<s32>(swapchain_height * frame_aspect);
    }

    const s32 offset_x = (swapchain_width - dst_width) / 2;
    const s32 offset_y = (swapchain_height - dst_height) / 2;

    return vk::Rect2D{{offset_x, offset_y}, {dst_width, dst_height}};
}

[[nodiscard]] vk::ImageBlit MakeImageBlitFit(s32 frame_width, s32 frame_height, s32 swapchain_width,
                                             s32 swapchain_height) {
    const auto& dst_rect = FitImage(frame_width, frame_height, swapchain_width, swapchain_height);

    return MakeImageBlit(frame_width, frame_height, dst_rect.extent.width, dst_rect.extent.height,
                         dst_rect.offset.x, dst_rect.offset.y);
}

// gow3: screenshot capture and ImGui overlays removed; the port presents directly.

Presenter::Presenter(Frontend::WindowSDL& window_, AmdGpu::Liverpool* liverpool_)
    : window{window_}, liverpool{liverpool_},
      instance{window, EmulatorSettings.GetGpuId(), EmulatorSettings.IsVkValidationEnabled(),
               EmulatorSettings.IsVkCrashDiagnosticEnabled()},
      draw_scheduler{instance, true}, present_scheduler{instance}, flip_scheduler{instance},
#ifdef __ANDROID__
      lsfg_requested{Gow3LsfgState::Initial()}, lsfg_watch{lsfg_requested},
      lsfg{Lsfg::Create(instance, lsfg_requested)},
      swapchain{instance, window, (std::getenv("GOW3_MALI_CPU_PRESENT") &&
            std::getenv("GOW3_MALI_CPU_PRESENT")[0] == '1') ? 0 : (lsfg ? lsfg->Multiplier() : 0)},
#else
      swapchain{instance, window},
#endif
      runtime{instance, draw_scheduler},
      rasterizer{std::make_unique<Rasterizer>(instance, draw_scheduler, runtime, liverpool)},
      texture_cache{rasterizer->GetTextureCache()} {
#ifdef __ANDROID__
    ApplyLsfgOutputMode();
#endif
    const u32 num_images = swapchain.GetImageCount();
    const vk::Device device = instance.GetDevice();

    // Create presentation frames.
    present_frames.resize(num_images);
    for (u32 i = 0; i < num_images; i++) {
        Frame& frame = present_frames[i];
        frame.id = i;
        auto fence = Check<"create present done fence">(
            device.createFence({.flags = vk::FenceCreateFlagBits::eSignaled}));
        frame.present_done = fence;
        free_queue.push(&frame);
    }

#ifdef __ANDROID__
    const char* async_opt = std::getenv("GOW3_MALI_ASYNC_PRESENT");
    mali_cpu_async = swapchain.UsesCpuPresentation() &&
                     instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
                     (!async_opt || async_opt[0] != '0');
    if (mali_cpu_async) {
        mali_cpu_last_vsync = Gow3Settings::Get().vsync.load();
        mali_cpu_worker = std::jthread(
            [this](std::stop_token stop) { MaliCpuPresentWorker(stop); });
        LOG_INFO(Render_Vulkan, "Mali async CPU presentation: independent GPU readbacks and AHB worker");
    }
#endif

    // Android uses direct guest-resolution patches and never selects a
    // reconstruction pass. Avoid compiling two unused compute pipelines,
    // creating descriptors and reserving intermediary render targets.
    if (!std::getenv("GOW3_ANDROID_PORT")) {
        fsr_pass.Create(device, instance.GetAllocator(), num_images);
    }
    pp_pass.Create(instance, present_scheduler, swapchain.GetSurfaceFormat().format);
    Gow3Overlay::Init(instance, swapchain.GetSurfaceFormat().format, num_images);

    const bool binary_cache = EmulatorSettingsImpl::Flag("GOW3_PIPELINE_BINARIES", true) &&
                              EmulatorSettings.IsPipelineCacheEnabled();
    const bool capture_only = EmulatorSettingsImpl::Flag("GOW3_PIPELINE_BINARY_ISOLATED", false) &&
                              EmulatorSettingsImpl::Flag("GOW3_PIPELINE_CAPTURE_ONLY", false);
    // Only the new explicitly selected Mali profiles request this prepass.
    // Do not change the established V3/Adreno startup or defeat user warmup=0.
    const char* prepare_cached = std::getenv("GOW3_MALI_PREPARE_CACHED_PIPELINES");
    const char* warmup_enabled = std::getenv("GOW3_BACKGROUND_WARMUP");
    if (prepare_cached && *prepare_cached == '1' &&
        (!warmup_enabled || *warmup_enabled != '0') &&
        std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5) {
        Gow3Overlay::SetLoading(true, 0, 0);
        PresentLoadingFrame();
        rasterizer->GetPipelineCache().PrepareCachedMaliPipelines([&](u32 done, u32 total) {
            Gow3Overlay::SetLoading(true, done, total);
            PresentLoadingFrame();
        });
        Gow3Overlay::SetLoading(false, 0, 0);
        return;
    }
    if (UseOnDemandPipelines(binary_cache, instance.GetPipelineBinaryGlobalKey().keySize != 0,
                            capture_only)) {
        rasterizer->GetPipelineCache().StartOnDemand();
        return;
    }

    // gow3: by default the cached pipelines load while the game runs (a corner note shows the
    // progress). Otherwise rebuilding them takes up to minutes before the first game frame:
    // show what is happening instead of a black window.
    const char* background_warmup = std::getenv("GOW3_BACKGROUND_WARMUP");
    // An explicit '0' disables both asynchronous and synchronous cached-pipeline
    // warmup. Previously it only disabled background warmup and fell through into
    // the synchronous WarmUp(), which can crash on Mali during stale cache loading.
    // Live pipeline compilation remains available when a draw needs it.
    if (background_warmup && *background_warmup == '0') {
        return;
    }
    if (std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5) {
        // Never fall through to Mali's crash-prone synchronous stale loader.
        rasterizer->GetPipelineCache().StartSafeMaliWarmUp();
        return;
    }
    if (rasterizer->GetPipelineCache().StartBackgroundWarmUp()) {
        return;
    }
    Gow3Overlay::SetLoading(true, 0, 0);
    PresentLoadingFrame();
    auto last = std::chrono::steady_clock::now();
    rasterizer->GetPipelineCache().WarmUp([&](u32 done, u32 total) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last < std::chrono::milliseconds(250)) {
            return;
        }
        last = now;
        Gow3Overlay::SetLoading(true, done, total);
        PresentLoadingFrame();
    });
    Gow3Overlay::SetLoading(false, 0, 0);

}

Presenter::~Presenter() {

    draw_scheduler.Finish();
    present_scheduler.Finish();
    flip_scheduler.Finish();
    Check(draw_scheduler.CommandBuffer().reset());
    Check(present_scheduler.CommandBuffer().reset());
    Check(flip_scheduler.CommandBuffer().reset());

#ifdef __ANDROID__
    if (mali_cpu_worker.joinable()) {
        // All accepted frames are retired before destroying their Vulkan buffers.
        mali_cpu_worker.request_stop();
        mali_cpu_jobs_cv.notify_all();
        mali_cpu_worker.join();
    }
#endif
    const vk::Device device = instance.GetDevice();
    for (auto& frame : present_frames) {
#ifdef __ANDROID__
        if (frame.mali_overlay_frame) {
            auto& ui = *frame.mali_overlay_frame;
            if (ui.image_view) device.destroyImageView(ui.image_view);
            if (ui.image) vmaDestroyImage(instance.GetAllocator(), ui.image, ui.allocation);
        }
        if (frame.mali_cpu_readback != VK_NULL_HANDLE) {
            vmaDestroyBuffer(instance.GetAllocator(), frame.mali_cpu_readback,
                             frame.mali_cpu_readback_allocation);
        }
#endif
        device.destroyImageView(frame.image_view);
        vmaDestroyImage(instance.GetAllocator(), frame.image, frame.allocation);
        device.destroyFence(frame.present_done);
    }
}


#ifdef __ANDROID__
// The async presenter is defined before the optional BMP diagnostic helper.
// Keep this declaration local; no capture work runs unless explicitly enabled.
static bool WriteMaliCaptureBmp(const std::string& filename, const u8* pixels,
                                u32 w, u32 h, vk::Format format);
void Presenter::MaliCpuPresentWorker(std::stop_token stop_token) {
    for (;;) {
        MaliCpuPresentJob job{};
        {
            std::unique_lock lock{mali_cpu_jobs_mutex};
            mali_cpu_jobs_cv.wait(lock, [&] {
                return !mali_cpu_jobs.empty() || stop_token.stop_requested();
            });
            if (mali_cpu_jobs.empty()) {
                if (stop_token.stop_requested()) return;
                continue;
            }
            job = mali_cpu_jobs.front();
            mali_cpu_jobs.pop_front();
        }
        if (job.perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::AsyncQueueDelay, job.queued_at);
        CompleteMaliCpuPresentation(job);
        {
            std::scoped_lock lock{mali_cpu_jobs_mutex};
            ASSERT_MSG(job.frame->id < mali_cpu_inflight.size() &&
                           mali_cpu_inflight[job.frame->id] != 0,
                       "Mali CPU present completion without an owned frame");
            --mali_cpu_inflight[job.frame->id];
            // The worker must finish touching the Frame BEFORE publishing it
            // back to the GPU owner. Claim/recreate can now never overlap this
            // job's completion bookkeeping.
            ReturnMaliCpuFrame(job.frame);
        }
        mali_cpu_jobs_cv.notify_all();
    }
}

void Presenter::CompleteMaliCpuPresentation(const MaliCpuPresentJob& job) {
    Frame* frame = job.frame;
    const bool mali_perf_sample = job.perf_sample;
    const VkDeviceSize required = VkDeviceSize(frame->width) * frame->height * 4;
        // Wait for this readback submission, not every outstanding GPU queue.
        // The present_done fence is signaled after the transfer completes.
        // A global device.waitIdle() serializes unrelated PanVK work per frame.
        const auto mali_fence_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                      : MaliPerfStats::TimePoint{};
        const auto done = instance.GetDevice().waitForFences(frame->present_done, true, ~0ull);
        if (mali_perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::FenceWait, mali_fence_start);
        if (done != vk::Result::eSuccess)
            present_scheduler.GetWorkSemaphore()->DumpSubmissionHistory(
                present_scheduler.GetWorkSemaphore()->KnownGpuTick() + 1);
        ASSERT_MSG(done == vk::Result::eSuccess,
                   "MALI_CPU_PRESENT readback fence failed: {}", vk::to_string(done));
        const auto mali_invalidate_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                           : MaliPerfStats::TimePoint{};
        const VkResult invalidate =
            vmaInvalidateAllocation(instance.GetAllocator(), frame->mali_cpu_readback_allocation,
                                    0, required * (1 + job.generated));
        if (mali_perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::Invalidate, mali_invalidate_start);
        ASSERT_MSG(invalidate == VK_SUCCESS,
                   "MALI_CPU_PRESENT invalidate failed: {}",
                   vk::to_string(vk::Result(invalidate)));
        const u8* pixels = static_cast<const u8*>(frame->mali_cpu_readback_mapped);
        // All generated copies precede the real-frame fence on this queue.
        // Only the worker touches the compositor, in source-frame order.
        if (job.generated) {
            std::scoped_lock lock{mali_cpu_swapchain_mutex};
            for (u32 i = 0; i < job.generated; ++i) {
                if (swapchain.AcquireNextImage() &&
                    swapchain.PresentCpuPixels(pixels + required * (i + 1),
                                               frame->width, frame->height, 0, false, 0))
                    mali_generated_presented.fetch_add(1, std::memory_order_relaxed);
            }
        }
        // Sampling the RGBA readback and hashing pixels was diagnostic only.
        // The actual readback + AHB delivery remain untouched.
        static const bool mali_probe_enabled = [] {
            const char* probe = std::getenv("GOW3_MALI_PRESENT_PROBE");
            const char* capture = std::getenv("GOW3_MALI_AUTOCAPTURE");
            const char* snapshots = std::getenv("GOW3_MALI_CPU_SNAPSHOTS");
            return (probe && probe[0] == '1') || (capture && capture[0] == '1') ||
                   (snapshots && snapshots[0] == '1');
        }();
        static u64 probe_count = 0;
        static bool mali_seen_nonblack = false;
        if (mali_probe_enabled) ++probe_count;
        const bool periodic_probe = mali_probe_enabled &&
                                    (probe_count <= 8 || probe_count % 120 == 0);
        if (mali_probe_enabled && (periodic_probe || !mali_seen_nonblack)) {
            u64 nonblack = 0, alpha_nonzero = 0, rgb_with_alpha = 0, sampled = 0;
            u64 rgb_hash = 14695981039346656037ull;
            for (VkDeviceSize i = 0; i + 3 < required; i += 4 * 64) {
                const bool has_rgb = (pixels[i] | pixels[i + 1] | pixels[i + 2]) != 0;
                const bool has_alpha = pixels[i + 3] != 0;
                nonblack += has_rgb;
                // A constant nonblack *count* need not mean a frozen frame.
                // Hash the sampled source RGB to distinguish actual changes.
                for (u32 channel = 0; channel < 3; ++channel) {
                    rgb_hash ^= pixels[i + channel];
                    rgb_hash *= 1099511628211ull;
                }
                alpha_nonzero += has_alpha;
                rgb_with_alpha += has_rgb && has_alpha;
                ++sampled;
            }
            if (nonblack && !mali_seen_nonblack) {
                mali_seen_nonblack = true;
                mali_capture_first_content.store(true, std::memory_order_release);
                LOG_WARNING(Render_Vulkan,
                            "GOW3_MALI_CAPTURE first_nonblack_output={} of {} at present_frame={}; "
                            "requesting complete guest/post/cpu capture of next accepted frame",
                            nonblack, sampled, probe_count);
            }
            if (periodic_probe || nonblack) {
                LOG_WARNING(Render_Vulkan,
                            "MALI_CPU_PRESENT_SOURCE frame={} size={}x{} nonblack={}/{} "
                            "alpha_nonzero={}/{} rgb_with_alpha={}/{} rgb_hash={:016x}",
                            probe_count, frame->width, frame->height, nonblack, sampled,
                            alpha_nonzero, sampled, rgb_with_alpha, sampled, rgb_hash);
            }
        }
        // Always-on lightweight game-frame probe: 64 RGB samples once per
        // 120 frames from memory already invalidated above. No new GPU work.
        static u64 visual_sequence = 0;
        const u64 visual_frame = job.is_game_frame && !job.is_reusing_frame
            ? ++visual_sequence : 0;
        const u64 visual_sample = visual_frame &&
            (visual_frame <= 4 || visual_frame % 120 == 0) ? visual_frame : 0;
        if (visual_sample && frame->width && frame->height) {
            u32 rgb = 0, alpha = 0, rgb_sum = 0, rgb_peak = 0;
            u64 hash = 14695981039346656037ull;
            for (u32 y = 0; y < 8; ++y) for (u32 x = 0; x < 8; ++x) {
                const auto* p = pixels + 4 * (u64((2*y+1)*frame->height/16) * frame->width +
                                              (2*x+1)*frame->width/16);
                rgb += (p[0] | p[1] | p[2]) != 0;
                alpha += p[3] != 0;
                rgb_sum += u32(p[0]) + u32(p[1]) + u32(p[2]);
                rgb_peak = std::max(rgb_peak, std::max({u32(p[0]), u32(p[1]), u32(p[2])}));
                for (u32 k=0; k<3; ++k) { hash ^= p[k]; hash *= 1099511628211ull; }
            }
            std::printf("GOW3_MALI_BLACK_SOURCE frame=%llu tick=%llu guest=%llx uid=%llu input=%ux%u output=%ux%u rgb=%u/64 alpha=%u/64 hash=%016llx rgb_mean=%.2f rgb_peak=%u\n",
                (unsigned long long)visual_sample, (unsigned long long)frame->ready_tick,
                (unsigned long long)frame->mali_black_guest_address,
                (unsigned long long)frame->mali_black_source_uid,
                frame->mali_black_input_width, frame->mali_black_input_height,
                frame->width, frame->height, rgb, alpha, (unsigned long long)hash,
                double(rgb_sum) / 192.0, rgb_peak);
        }
        if (frame->mali_capture_frame) {
            const char* dir = std::getenv("GOW3_MALI_CAPTURE_DIR");
            char path[512];
            std::snprintf(path, sizeof(path), "%s/cpu_%03u_%ux%u.bmp",
                          dir && *dir ? dir : "out/dump", frame->mali_capture_frame,
                          frame->width, frame->height);
            const bool ok = WriteMaliCaptureBmp(path, pixels, frame->width, frame->height,
                                                swapchain.GetSurfaceFormat().format);
            std::printf("GOW3_MALI_CAPTURE stage=cpu frame=%u path=%s ok=%d\n",
                        frame->mali_capture_frame, path, int(ok));
        }
        const auto mali_ahb_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                    : MaliPerfStats::TimePoint{};
        bool sent = false;
        if (mali_cpu_async) {
            std::scoped_lock lock{mali_cpu_swapchain_mutex};
            const auto acquire_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                        : MaliPerfStats::TimePoint{};
            if (swapchain.AcquireNextImage()) {
                if (mali_perf_sample)
                    MaliPerfStats::Record(MaliPerfStats::Stage::AcquireAhb, acquire_start);
                sent = swapchain.PresentCpuPixels(
                    pixels, frame->width, frame->height, frame->mali_capture_frame,
                    mali_perf_sample, visual_sample);
            } else {
                LOG_WARNING(Render_Vulkan, "Mali async AHB unavailable; dropping this presentation");
            }
        } else {
            sent = swapchain.PresentCpuPixels(
                pixels, frame->width, frame->height, frame->mali_capture_frame,
                mali_perf_sample, visual_sample);
        }
        if (mali_perf_sample) {
            MaliPerfStats::Record(MaliPerfStats::Stage::AhbTotal, mali_ahb_start);
            MaliPerfStats::ReportIfDue();
        }
        if (MaliVisualTrace::Enabled(instance.GetPhysicalDevice().getProperties().vendorID)) {
            MaliVisualTrace::ReportPresented(
                frame->mali_trace_flip, frame->mali_trace_guest_address,
                frame->mali_trace_source_uid, frame->width, frame->height, sent);
        }

    if (!mali_cpu_async && !job.is_reusing_frame && job.is_game_frame)
        DebugState.IncFlipFrameNum();
}

void Presenter::ReturnMaliCpuFrame(Frame* frame) {
    // Both fresh and redraw frames were claimed exclusively. At this point
    // both the GPU fence and AHB copy have completed, and the worker no
    // longer reads this Frame.
    {
        std::scoped_lock lock{free_mutex};
        last_submit_frame.store(frame, std::memory_order_release);
        free_queue.push(frame);
    }
    free_cv.notify_one();
}
#endif

bool Presenter::IsVideoOutSurface(const AmdGpu::ColorBuffer& color_buffer) const {
    return std::ranges::find(vo_buffers_addr, color_buffer.Address()) != vo_buffers_addr.cend();
}

void Presenter::RecreateFrame(Frame* frame, u32 width, u32 height) {
    const vk::Device device = instance.GetDevice();
    if (frame->image_view) {
        device.destroyImageView(frame->image_view);
    }
    if (frame->image) {
        vmaDestroyImage(instance.GetAllocator(), frame->image, frame->allocation);
    }

    const vk::Format format = swapchain.GetSurfaceFormat().format;
    const vk::ImageCreateInfo image_info = {
        .flags = vk::ImageCreateFlagBits::eMutableFormat,
        .imageType = vk::ImageType::e2D,
        .format = format,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .usage = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferDst |
                 vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eSampled,
    };

    const VmaAllocationCreateInfo alloc_info = {
        .flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .requiredFlags = 0,
        .preferredFlags = 0,
        .pool = VK_NULL_HANDLE,
        .pUserData = nullptr,
    };

    VkImage unsafe_image{};
    VkImageCreateInfo unsafe_image_info = static_cast<VkImageCreateInfo>(image_info);

    VkResult result = vmaCreateImage(instance.GetAllocator(), &unsafe_image_info, &alloc_info,
                                     &unsafe_image, &frame->allocation, nullptr);
    if (result != VK_SUCCESS) [[unlikely]] {
        LOG_CRITICAL(Render_Vulkan, "Failed allocating texture with error {}",
                     vk::to_string(vk::Result{result}));
        UNREACHABLE();
    }
    frame->image = vk::Image{unsafe_image};
    SetObjectName(device, frame->image, "Frame image #{}", frame->id);

    const vk::ImageViewCreateInfo view_info = {
        .image = frame->image,
        .viewType = vk::ImageViewType::e2D,
        .format = format,
        .subresourceRange{
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
    auto view = Check<"create frame image view">(device.createImageView(view_info));
    frame->image_view = view;
    frame->width = width;
    frame->height = height;

    frame->is_hdr = swapchain.GetHDR();
}

Frame* Presenter::PrepareLastFrame() {
    if (last_submit_frame == nullptr) {
        return nullptr;
    }

    Frame* frame = last_submit_frame;
#ifdef __ANDROID__
    if (swapchain.UsesCpuPresentation()) {
        // Atomically claim a free completed frame, or skip this host redraw.
        // A guest flip may have taken the same pointer since it was published.
        std::scoped_lock lock{free_mutex};
        frame = last_submit_frame.load(std::memory_order_acquire);
        if (!frame) return nullptr;
        bool claimed = false;
        const auto count = free_queue.size();
        for (size_t i = 0; i < count; ++i) {
            auto* candidate = free_queue.front();
            free_queue.pop();
            if (!claimed && candidate == frame) claimed = true;
            else free_queue.push(candidate);
        }
        if (!claimed) return nullptr;
        last_submit_frame.store(nullptr, std::memory_order_release);
    }
#endif

    while (true) {
        vk::Result result = instance.GetDevice().waitForFences(frame->present_done, false,
                                                               std::numeric_limits<u64>::max());
        if (result == vk::Result::eSuccess) {
            break;
        }
        if (result == vk::Result::eTimeout) {
            continue;
        }
        ASSERT_MSG(result != vk::Result::eErrorDeviceLost,
                   "Device lost during waiting for a frame");
    }

#ifdef __ANDROID__
    // CPU presentation restores GENERAL, not SHADER_READ_ONLY_OPTIMAL.
    // The completed presentation fence already guarantees the image is ready;
    // keep the original producer semaphore and avoid an invalid layout transition.
    if (swapchain.UsesCpuPresentation()) return frame;
#endif
    auto& scheduler = flip_scheduler;
    scheduler.EndRendering();
    const auto cmdbuf = scheduler.CommandBuffer();

    const auto frame_subresources = vk::ImageSubresourceRange{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = VK_REMAINING_ARRAY_LAYERS,
    };

    const auto pre_barrier =
        vk::ImageMemoryBarrier2{.srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                                .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentRead,
                                .dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                                .dstAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
                                .oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                                .newLayout = vk::ImageLayout::eGeneral,
                                .image = frame->image,
                                .subresourceRange{frame_subresources}};

    cmdbuf.pipelineBarrier2(vk::DependencyInfo{
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &pre_barrier,
    });

    // Flush frame creation commands.
    frame->ready_semaphore = scheduler.GetWorkSemaphore()->Handle();
    frame->ready_tick = scheduler.CurrentTick();
    SubmitInfo info{};
    scheduler.Flush(info);
    return frame;
}

static vk::Format GetFrameViewFormat(const Libraries::VideoOut::PixelFormat format) {
    switch (format) {
    case Libraries::VideoOut::PixelFormat::A8B8G8R8Srgb:
        return vk::Format::eR8G8B8A8Srgb;
    case Libraries::VideoOut::PixelFormat::A8R8G8B8Srgb:
        return vk::Format::eB8G8R8A8Srgb;
    case Libraries::VideoOut::PixelFormat::A2R10G10B10:
    case Libraries::VideoOut::PixelFormat::A2R10G10B10Srgb:
    case Libraries::VideoOut::PixelFormat::A2R10G10B10Bt2020Pq:
        return vk::Format::eA2R10G10B10UnormPack32;
    default:
        break;
    }
    UNREACHABLE_MSG("Unknown format={}", static_cast<u32>(format));
    return {};
}

// Bounded BMP preview; the ZIP log exporter compresses these images.
static bool WriteMaliCaptureBmp(const std::string& filename, const u8* pixels, u32 w, u32 h,
                                vk::Format format) {
    if (!pixels || !w || !h || w > 4096 || h > 4096) return false;
    bool bgra = false;
    switch (format) {
    case vk::Format::eR8G8B8A8Unorm:
    case vk::Format::eR8G8B8A8Srgb: bgra = false; break;
    case vk::Format::eB8G8R8A8Unorm:
    case vk::Format::eB8G8R8A8Srgb: bgra = true; break;
    default: return false; // Packed HDR must never be misread as 8-bit RGB.
    }
    constexpr u32 max_width = 960, max_height = 540;
    const u32 dw = std::min(w, max_width), dh = std::min(h, max_height);
    const u32 stride = (dw * 3 + 3) & ~u32{3};
    const u32 byte_count = stride * dh;
    std::array<u8, 54> header{};
    header[0] = 'B'; header[1] = 'M';
    const auto put16 = [&](size_t pos, u32 value) {
        header[pos] = u8(value); header[pos + 1] = u8(value >> 8);
    };
    const auto put32 = [&](size_t pos, u32 value) {
        for (int i = 0; i < 4; ++i) header[pos + i] = u8(value >> (8 * i));
    };
    put32(2, 54 + byte_count); put32(10, 54); put32(14, 40);
    put32(18, dw); put32(22, dh); put16(26, 1); put16(28, 24); put32(34, byte_count);
    FILE* f = std::fopen(filename.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(header.data(), 1, header.size(), f) == header.size();
    std::vector<u8> row(stride);
    for (u32 y = 0; ok && y < dh; ++y) {
        std::fill(row.begin(), row.end(), u8{0});
        const u32 sy = u32((u64(dh - y - 1) * h) / dh);
        for (u32 x = 0; x < dw; ++x) {
            const u32 sx = u32((u64(x) * w) / dw);
            const u8* in = pixels + (size_t(sy) * w + sx) * 4;
            u8* out = row.data() + size_t(x) * 3;
            out[0] = bgra ? in[0] : in[2];
            out[1] = in[1];
            out[2] = bgra ? in[2] : in[0];
        }
        ok = std::fwrite(row.data(), 1, row.size(), f) == row.size();
    }
    if (std::fclose(f) != 0) ok = false;
    return ok;
}

// gow3: raw copy of an image for GOW3_FRAME_DUMP_TRIGGER, written once the GPU is done.
static void DumpRaw(const Instance& instance, Scheduler& scheduler, vk::CommandBuffer cmdbuf,
                    vk::Image image, vk::ImageLayout layout, u32 w, u32 h, const char* name,
                    int index, bool bitmap = false,
                    vk::Format physical_format = vk::Format::eR8G8B8A8Unorm) {
    // Diagnostic preview is valid only for 32-bit RGBA/BGRA. Do not copy
    // unknown compressed/HDR formats into an undersized 4-byte staging buffer.
    if (bitmap && physical_format != vk::Format::eR8G8B8A8Unorm &&
        physical_format != vk::Format::eR8G8B8A8Srgb &&
        physical_format != vk::Format::eB8G8R8A8Unorm &&
        physical_format != vk::Format::eB8G8R8A8Srgb) {
        LOG_WARNING(Render_Vulkan, "GOW3_MALI_CAPTURE skip stage={} unsupported format={}",
                    name, vk::to_string(physical_format));
        return;
    }
    const VkBufferCreateInfo buffer_ci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                       .size = VkDeviceSize(w) * h * 4,
                                       .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    const VmaAllocationCreateInfo alloc_ci{
        .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
    VkBuffer buffer{};
    VmaAllocation allocation{};
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(instance.GetAllocator(), &buffer_ci, &alloc_ci, &buffer, &allocation,
                        &info) != VK_SUCCESS) {
        return;
    }
    cmdbuf.copyImageToBuffer(image, layout, buffer,
                             vk::BufferImageCopy{.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                                                 .imageExtent = {w, h, 1}});
    const char* dir = std::getenv(bitmap ? "GOW3_MALI_CAPTURE_DIR" : "GOW3_DUMP_DIR");
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%s_%03d_%ux%u.%s",
                  dir && *dir ? dir : "out/dump", name, index, w, h, bitmap ? "bmp" : "raw");
    scheduler.DeferPriorityOperation([allocator = instance.GetAllocator(), buffer, allocation, info,
                                      size = buffer_ci.size, file = std::string{path},
                                      bitmap, physical_format, w, h, stage = std::string{name}] {
        const VkResult invalidated = vmaInvalidateAllocation(allocator, allocation, 0, VK_WHOLE_SIZE);
        bool ok = invalidated == VK_SUCCESS;
        if (ok && bitmap) {
            ok = WriteMaliCaptureBmp(file, static_cast<const u8*>(info.pMappedData), w, h,
                                     physical_format);
            std::printf("GOW3_MALI_CAPTURE stage=%s size=%ux%u path=%s ok=%d format=%s\n",
                        stage.c_str(), w, h, file.c_str(), int(ok),
                        vk::to_string(physical_format).c_str());
        } else if (ok) {
            if (FILE* f = std::fopen(file.c_str(), "wb")) {
                ok = std::fwrite(info.pMappedData, 1, size, f) == size;
                if (std::fclose(f) != 0) ok = false;
            } else ok = false;
        }
        if (!ok) std::printf("GOW3_MALI_CAPTURE error stage=%s file=%s\n",
                             stage.c_str(), file.c_str());
        vmaDestroyBuffer(allocator, buffer, allocation);
    });
}

Frame* Presenter::PrepareFrame(const Libraries::VideoOut::BufferAttributeGroup& attribute,
                               VAddr cpu_address) {
#ifdef __ANDROID__
    const bool perf_prepare = MaliPerfStats::SamplePrepare();
    const MaliPerfStats::Scoped perf_prepare_scope{
        MaliPerfStats::Stage::PrepareFrame, perf_prepare};
#endif
    // gow3: GOW3_FRAME_DUMP_TRIGGER=<file>: when the file exists it is removed and this frame's
    // guest display buffer and presented image are written to GOW3_DUMP_DIR (default out/dump)
    // as raw 32-bit pixels (menus and movies included; the upscaler dumps scene frames only).
    static const char* frame_dump_trigger = std::getenv("GOW3_FRAME_DUMP_TRIGGER");
    static int frame_dump_index = 0;
    static u32 mali_flip_index = 0;
    const bool manual_dump = frame_dump_trigger && std::remove(frame_dump_trigger) == 0;
    const char* capture_setting = std::getenv("GOW3_MALI_AUTOCAPTURE");
    const bool mali_auto = capture_setting && capture_setting[0] == '1' &&
                           instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    // CPU-only snapshots use the existing present readback; they do NOT enqueue
    // any extra Vulkan image copies. Use these when Mali GPU captures are disabled.
    const char* cpu_snapshot_setting = std::getenv("GOW3_MALI_CPU_SNAPSHOTS");
    const bool mali_cpu_snapshots = !mali_auto && cpu_snapshot_setting &&
                                    cpu_snapshot_setting[0] == '1' &&
                                    instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    // Count only accepted guest frames. Nonblocking PanVK can reject a flip
    // before GetRenderFrame; counting those discarded frames skipped EVERY
    // diagnostic image on the user's actual run.
    // The actual guest flip, not arbitrary draws into any of the game's
    // registered display targets, defines the GSR2 camera/depth frame.
    // This is a no-op for Native AA, desktop and other upscalers.
    rasterizer->Gsr2OnVideoOutFlip(cpu_address);
    // gow3: scaled upscaler presets: the output-size display buffer drawn by the port.
    TemporalUpscaler::Display display{};
    bool upscaled = rasterizer->GetUpscaler().DisplayOverride(cpu_address, display);
    if (std::getenv("GOW3_GSR2_AUTO_PROBE")) {
        static unsigned requests = 0;
        // GoW III's 3-buffer rotation aliases one address at period 1200.
        // Always inspect three consecutive flip slots at each heartbeat.
        if (++requests <= 12 || requests % 1200 <= 2)
            std::printf("GSR2_PRESENTER actual_guest=%#llx override=%d count=%u\n",
                        static_cast<unsigned long long>(cpu_address), int(upscaled), requests);
    }
    VideoCore::ImageId image_id{};
    if (!upscaled) {
        auto desc = VideoCore::TextureCache::ImageDesc{attribute, cpu_address};
        image_id = texture_cache.FindImage(desc);
        texture_cache.UpdateImage(image_id);
        // Canonical source: after all PS4 display-copy and UI draws, this is
        // the exact registered VideoOut framebuffer presented without GSR2.
        // Native AA now reads THIS image, not the last forward LDR attachment.
        // Failure leaves the original guest display image intact.
        upscaled = rasterizer->GetUpscaler().PresentGsr2FromGuestDisplay(image_id, display);
    }

#ifdef __ANDROID__
    // Mali's working CPU/linear-AHB presenter returns before the normal Vulkan
    // Present() branch calls SetExpectedGameSize(). As a result its intermediate
    // frame stayed at the 1920x1080 constructor default forever, even when a
    // verified 960x540 game patch and 1280x720 Android output were selected.
    // Resize before GetRenderFrame(), so pp_pass renders directly into the
    // smaller intermediate image and the GPU -> CPU readback transfers fewer
    // pixels. Keep the existing AHB's output size and composition unchanged.
    if (swapchain.UsesCpuPresentation()) {
        const char* reduce = std::getenv("GOW3_MALI_PRESENT_REDUCE");
        if (!reduce || reduce[0] != '0') {
            const vk::Extent2D output = swapchain.GetExtent();
            u32 target_w = output.width, target_h = output.height;
            static const vk::Extent2D verified_patch = [] {
                const char* status = std::getenv("GOW3_RESOLUTION_STATUS");
                const char* input = std::getenv("GOW3_PATCH_INPUT_RES");
                unsigned w = 0, h = 0;
                char extra = 0;
                // The launcher grants this status only after matching game
                // identity, version, eboot SHA and all patch signatures.
                if (status && input &&
                    std::strcmp(status, "verified-direct-game-patch") == 0 &&
                    std::sscanf(input, "%ux%u%c", &w, &h, &extra) == 2 &&
                    w >= 320 && h >= 180 && w <= 3840 && h <= 2160)
                    return vk::Extent2D{w, h};
                return vk::Extent2D{};
            }();
            if (verified_patch.width && verified_patch.height &&
                verified_patch.width <= output.width &&
                verified_patch.height <= output.height) {
                target_w = verified_patch.width;
                target_h = verified_patch.height;
            }
            // Prevent a 0x0 swapchain during an Android surface transition.
            if (target_w && target_h) {
                const char* native_extent = std::getenv("GOW3_MALI_PRESENT_NATIVE_EXTENT");
                if (native_extent && native_extent[0] == '1') {
                    // Verified native AHB dimensions must be retained exactly.
                    // 752x424 is intentionally not 16:9; aspect fitting here
                    // truncated it to 752x423, forcing another scale/copy.
                    expected_frame_width = target_w;
                    expected_frame_height = target_h;
                } else {
                    SetExpectedGameSize(s32(target_w), s32(target_h));
                }
            }
        }
    }
#endif

    Frame* frame = GetRenderFrame(true);
    if (!frame) return nullptr; // PanVK: no available present frame; defer PM4 flip.
    const u32 mali_index = (mali_auto || mali_cpu_snapshots) ? ++mali_flip_index : 0;
    bool first_content = false;
#ifdef __ANDROID__
    if (mali_auto || mali_cpu_snapshots) {
        first_content = mali_capture_first_content.exchange(false, std::memory_order_acq_rel);
    }
#endif
    // Capture immediately, at a few increasingly spaced startup frames,
    // and again after the longer startup/scene transition.
    const bool scheduled = (mali_auto || mali_cpu_snapshots) &&
                           (mali_index == 1 || mali_index == 4 || mali_index == 12 ||
                            mali_index == 32 || mali_index == 120 || mali_index == 360 ||
                            mali_index == 480 || mali_index == 720);
    const bool image_capture = mali_auto && (scheduled || first_content);
    const bool cpu_only_capture = mali_cpu_snapshots && (scheduled || first_content);
    // Only full GPU capture calls DumpRaw() and inserts extra Vulkan readbacks.
    const bool frame_dump = manual_dump || image_capture;
    const int selected_dump_index = image_capture ? int(mali_index) : frame_dump_index;
    frame->mali_capture_frame = (image_capture || cpu_only_capture) ? mali_index : 0;
    frame->mali_trace_flip = 0;
    frame->mali_trace_guest_address = 0;
    frame->mali_trace_source_uid = 0;
    const bool visual_trace = MaliVisualTrace::Enabled(
        instance.GetPhysicalDevice().getProperties().vendorID);
    if (visual_trace) {
        frame->mali_trace_flip = MaliVisualTrace::Add(MaliVisualTrace::Counts::prepared);
        frame->mali_trace_guest_address = cpu_address;
        if (!upscaled) {
            frame->mali_trace_source_uid = texture_cache.GetImage(image_id).image_uid;
        }
        if (MaliVisualTrace::Sample(frame->mali_trace_flip) || image_capture) {
            std::printf("GOW3_MALI_VISUAL event=videoout_prepare flip=%llu "
                        "guest=%#llx source_uid=%llu upscaled=%d "
                        "frame_slot=%u capture=%u\n",
                        (unsigned long long)frame->mali_trace_flip,
                        (unsigned long long)cpu_address,
                        (unsigned long long)frame->mali_trace_source_uid,
                        int(upscaled), unsigned(frame->id), frame->mali_capture_frame);
        }
    }
    if (image_capture) {
        LOG_WARNING(Render_Vulkan,
                    "GOW3_MALI_CAPTURE accepted_frame={} first_content={} guest={:#x}",
                    mali_index, first_content, cpu_address);
    }
    if (cpu_only_capture) {
        LOG_WARNING(Render_Vulkan,
                    "GOW3_MALI_CPU_SNAPSHOT accepted_frame={} first_content={} guest={:#x} "
                    "additional_gpu_copies=0", mali_index, first_content, cpu_address);
    }

    const auto frame_subresources = vk::ImageSubresourceRange{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = VK_REMAINING_ARRAY_LAYERS,
    };

    const auto pre_barrier = vk::ImageMemoryBarrier2{
        .srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentRead,
        .dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        .dstAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
        .oldLayout = vk::ImageLayout::eUndefined,
        .newLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .image = frame->image,
        .subresourceRange{frame_subresources},
    };

    draw_scheduler.EndRendering();
    const auto cmdbuf = draw_scheduler.CommandBuffer();
    cmdbuf.pipelineBarrier2(vk::DependencyInfo{
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &pre_barrier,
    });

    VideoCore::ImageViewInfo view_info{};
    view_info.format = GetFrameViewFormat(attribute.attrib.pixel_format);
    // Exclude alpha from output frame to avoid blending with UI.
    view_info.mapping.a = vk::ComponentSwizzle::eOne;
    // Correct driver-dependent red/blue inversion at final presentation only.
    // Do not reinterpret guest render targets, depth, or CPU readback memory.
    if (Gow3Settings::Get().swap_rb.load()) {
        view_info.mapping.r = vk::ComponentSwizzle::eB;
        view_info.mapping.b = vk::ComponentSwizzle::eR;
    }

    vk::ImageView image_view{};
    vk::Extent2D image_size{};
    if (upscaled) {
        const auto device = instance.GetDevice();
        image_view = Check(device.createImageView({
            .image = display.image,
            .viewType = vk::ImageViewType::e2D,
            .format = view_info.format,
            .components = {view_info.mapping.r, view_info.mapping.g,
                           view_info.mapping.b, view_info.mapping.a},
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        }));
        draw_scheduler.DeferOperation([device, image_view] { device.destroyImageView(image_view); });
        image_size = vk::Extent2D{display.width, display.height};
        const vk::ImageMemoryBarrier2 to_read{
            .srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
            .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eAllCommands,
            .dstAccessMask = vk::AccessFlagBits2::eShaderRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
            .image = display.image,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        };
        cmdbuf.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &to_read});
    } else {
        auto& image = texture_cache.GetImage(image_id);
        if (frame_dump) {
            runtime.Transit(&image, vk::ImageLayout::eTransferSrcOptimal,
                            vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferRead);
            runtime.FlushBarriers();
            DumpRaw(instance, draw_scheduler, cmdbuf, image.GetImage(),
                    vk::ImageLayout::eTransferSrcOptimal, image.info.size.width,
                    image.info.size.height, image_capture ? "guest" : "display",
                    selected_dump_index, image_capture,
                    image.backing->image.image_ci.format);
        }
        image_view = *image.FindView(view_info).image_view;
        image_size = vk::Extent2D{image.info.size.width, image.info.size.height};
        runtime.Transit(&image, vk::ImageLayout::eShaderReadOnlyOptimal,
                        vk::PipelineStageFlagBits2::eFragmentShader,
                        vk::AccessFlagBits2::eShaderRead);
        runtime.FlushBarriers();
    }
    frame->mali_black_guest_address = cpu_address;
    frame->mali_black_source_uid = upscaled ? 0 : texture_cache.GetImage(image_id).image_uid;
    frame->mali_black_input_width = image_size.width;
    frame->mali_black_input_height = image_size.height;
    expected_ratio = static_cast<float>(image_size.width) / static_cast<float>(image_size.height);

    // gow3: FSR 1, RCAS and its strength come from the in-game menu, every frame.
    const auto& graphics = Gow3Settings::Get();
    const bool native_android = std::getenv("GOW3_ANDROID_PORT") != nullptr;
    fsr_settings.enable = !native_android && graphics.fsr1;
    fsr_settings.use_rcas = !native_android && graphics.rcas;
    fsr_settings.rcas_attenuation = Gow3Graphics::RcasAttenuation(graphics.rcas_strength);
    Gow3Settings::Get().image_width = int(image_size.width);
    Gow3Settings::Get().image_height = int(image_size.height);
    Gow3Settings::Get().window_width = int(frame->width);
    Gow3Settings::Get().window_height = int(frame->height);
    Gow3Settings::Get().rcas_applied =
        fsr_settings.use_rcas &&
        Gow3Graphics::FsrPassRuns(fsr_settings.enable, true, int(image_size.width), int(image_size.height),
                                  int(frame->width), int(frame->height));
    // The pass is not created on Android. Never dispatch or touch its
    // uninitialized descriptor/pipeline resources on that presentation path.
    if (!native_android) {
        image_view = fsr_pass.Render(cmdbuf, image_view, image_size, {frame->width, frame->height},
                                     fsr_settings, frame->is_hdr);
    }

    // Vulkan has no sRGB variant of the 10-bit format, so an A2R10G10B10Srgb buffer reaches
    // the post process pass still sRGB encoded and has to be decoded there instead.
    pp_settings.srgb_input =
        attribute.attrib.pixel_format == Libraries::VideoOut::PixelFormat::A2R10G10B10Srgb;
    pp_pass.Render(cmdbuf, image_view, image_size, *frame, pp_settings);
    if (frame_dump) {
        // The presented image as the swapchain blit reads it (General after the pass).
        const vk::MemoryBarrier2 done{.srcStageMask = vk::PipelineStageFlagBits2::eAllCommands,
                                      .srcAccessMask = vk::AccessFlagBits2::eMemoryWrite,
                                      .dstStageMask = vk::PipelineStageFlagBits2::eTransfer,
                                      .dstAccessMask = vk::AccessFlagBits2::eTransferRead};
        cmdbuf.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &done});
        DumpRaw(instance, draw_scheduler, cmdbuf, frame->image, vk::ImageLayout::eGeneral,
                frame->width, frame->height, image_capture ? "post" : "output",
                selected_dump_index, image_capture, swapchain.GetSurfaceFormat().format);
        if (manual_dump) ++frame_dump_index;
    }

    // Flush frame creation commands.
    frame->ready_semaphore = draw_scheduler.GetWorkSemaphore()->Handle();
    frame->ready_tick = draw_scheduler.CurrentTick();
    SubmitInfo info{};
    draw_scheduler.Flush(info);

    // gow3: the GPU command thread runs at most GOW3_FRAMES_AHEAD (default 1) guest frames
    // ahead of the GPU: it waits here for the frame that many flips back. When the GPU is the
    // bottleneck it finishes frames at an even rate; without this bound the command thread ran
    // ahead and then blocked wherever a resource ran out, so flips (and the guest's frame
    // timing) came in bursts: 12.5/25 ms alternation at 80 FPS. 0 turns it off.
    // The in-game menu changes it live (Gow3Settings::frames_queued; GOW3_FRAMES_AHEAD at start).
    const u32 frames_ahead = u32(std::max(0, Gow3Settings::Get().frames_queued.load()));
    if (!frames_ahead) {
        recent_frame_ticks.clear();
    } else {
        recent_frame_ticks.push_back(frame->ready_tick);
        while (recent_frame_ticks.size() > frames_ahead) {
            const u64 tick = recent_frame_ticks.front();
            recent_frame_ticks.pop_front();
            if (recent_frame_ticks.size() == frames_ahead) {
#ifdef __ANDROID__
                const auto wait_start = perf_prepare ? MaliPerfStats::Clock::now()
                                                    : MaliPerfStats::TimePoint{};
#endif
                draw_scheduler.Wait(tick);
#ifdef __ANDROID__
                if (perf_prepare)
                    MaliPerfStats::Record(MaliPerfStats::Stage::FramesAheadWait, wait_start);
#endif
            }
        }
    }
    return frame;
}

Frame* Presenter::PrepareBlankFrame(bool present_thread) {
    // Request a free presentation frame.
    Frame* frame = GetRenderFrame(!present_thread);
    if (!frame) return nullptr;

    auto& scheduler = present_thread ? present_scheduler : draw_scheduler;
    scheduler.EndRendering();

    const auto cmdbuf = scheduler.CommandBuffer();

    constexpr vk::ImageSubresourceRange simple_subresource = {
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .levelCount = 1,
        .layerCount = 1,
    };
    const auto pre_barrier = vk::ImageMemoryBarrier2{
        .srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentRead,
        .dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        .dstAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
        .oldLayout = vk::ImageLayout::eUndefined,
        .newLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .image = frame->image,
        .subresourceRange = simple_subresource,
    };

    const auto post_barrier = vk::ImageMemoryBarrier2{
        .srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderRead,
        .oldLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .newLayout = vk::ImageLayout::eGeneral,
        .image = frame->image,
        .subresourceRange = simple_subresource,
    };

    const vk::RenderingAttachmentInfo attachment = {
        .imageView = frame->image_view,
        .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
    };
    const vk::RenderingInfo rendering_info = {
        .renderArea =
            {
                .extent = {frame->width, frame->height},
            },
        .layerCount = 1,
        .colorAttachmentCount = 1u,
        .pColorAttachments = &attachment,
    };

    cmdbuf.pipelineBarrier2(vk::DependencyInfo{
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &pre_barrier,
    });

    cmdbuf.beginRendering(rendering_info);
    cmdbuf.endRendering();

    cmdbuf.pipelineBarrier2(vk::DependencyInfo{
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &post_barrier,
    });

    // Flush frame creation commands.
    frame->ready_semaphore = scheduler.GetWorkSemaphore()->Handle();
    frame->ready_tick = scheduler.CurrentTick();
    SubmitInfo info{};
    scheduler.Flush(info);
    return frame;
}

void Presenter::PresentLoadingFrame() {
    if (window.GetWidth() == 0 || window.GetHeight() == 0) {
        return;
    }
#ifdef __ANDROID__
    if (swapchain.UsesCpuPresentation()) {
        // Present owns resize and AHB acquisition synchronization.
        SetExpectedGameSize(window.GetWidth(), window.GetHeight());
        if (auto* frame = PrepareBlankFrame(true)) Present(frame, false, false);
        return;
    }
#endif
    swapchain.UpdateVsync();
    if (window.GetWidth() != swapchain.GetWidth() || window.GetHeight() != swapchain.GetHeight()) {
        swapchain.Recreate(window.GetWidth(), window.GetHeight());
    }
    if (!swapchain.AcquireNextImage()) {
        return;
    }
    const vk::Image image = swapchain.Image();
    const vk::Extent2D extent = swapchain.GetExtent();
    const auto cmdbuf = present_scheduler.CommandBuffer();
    const vk::ImageSubresourceRange range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .levelCount = 1,
        .layerCount = VK_REMAINING_ARRAY_LAYERS,
    };
    const auto acquire_queues = swapchain.AcquireQueues();
    const auto release_queues = swapchain.ReleaseQueues();
    const auto barrier = [&](vk::ImageLayout from, vk::ImageLayout to, vk::AccessFlags src,
                             vk::AccessFlags dst) {
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                               vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                               vk::ImageMemoryBarrier{
                                   .srcAccessMask = src,
                                   .dstAccessMask = dst,
                                   .oldLayout = from,
                                   .newLayout = to,
                                   .srcQueueFamilyIndex = from == vk::ImageLayout::eUndefined ? acquire_queues.first
                                       : to == swapchain.PresentLayout() ? release_queues.first : VK_QUEUE_FAMILY_IGNORED,
                                   .dstQueueFamilyIndex = from == vk::ImageLayout::eUndefined ? acquire_queues.second
                                       : to == swapchain.PresentLayout() ? release_queues.second : VK_QUEUE_FAMILY_IGNORED,
                                   .image = image,
                                   .subresourceRange = range,
                               });
    };
    barrier(vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal, {},
            vk::AccessFlagBits::eTransferWrite);
    cmdbuf.clearColorImage(image, vk::ImageLayout::eTransferDstOptimal,
                           vk::ClearColorValue{std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}},
                           range);
    barrier(vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eColorAttachmentOptimal,
            vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eColorAttachmentWrite);
    Gow3Overlay::Render(cmdbuf, swapchain.ImageView(), extent);
    barrier(vk::ImageLayout::eColorAttachmentOptimal, swapchain.PresentLayout(),
            vk::AccessFlagBits::eColorAttachmentWrite, {});
    SubmitInfo info{};
    AddImageAcquiredWait(info, swapchain.GetImageAcquiredSemaphore());
    info.AddSignal(swapchain.GetPresentReadySemaphore());
    present_scheduler.Flush(info);
    {
        std::scoped_lock submit_lock{Scheduler::submit_mutex};
        swapchain.Present();
    }
    // A few frames a second during start-up: waiting keeps semaphores and the swapchain simple.
    present_scheduler.Finish();
}

void Presenter::Present(Frame* frame, bool is_reusing_frame, bool is_game_frame) {
    // Free the frame for reuse
    if (!frame) return;
    const auto free_frame = [&] {
        bool return_frame = !is_reusing_frame;
#ifdef __ANDROID__
        return_frame |= swapchain.UsesCpuPresentation();
        // Early drop (minimize or failed acquire) did not submit present_done.
        // Its already-signaled fence does not prove the producer finished.
        // Only this exceptional path needs the exact producer timeline wait.
        if (swapchain.UsesCpuPresentation() && frame->ready_semaphore && frame->ready_tick) {
            const vk::SemaphoreWaitInfo producer_wait{
                .semaphoreCount = 1,
                .pSemaphores = &frame->ready_semaphore,
                .pValues = &frame->ready_tick,
            };
            const auto result = instance.GetDevice().waitSemaphores(
                &producer_wait, std::numeric_limits<u64>::max());
            if (result != vk::Result::eSuccess)
                draw_scheduler.GetWorkSemaphore()->DumpSubmissionHistory(frame->ready_tick);
            ASSERT_MSG(result == vk::Result::eSuccess,
                       "Mali dropped frame producer failed: {}", vk::to_string(result));
        }
#endif
        if (return_frame) {
            std::scoped_lock fl{free_mutex};
            last_submit_frame = frame;
            free_queue.push(frame);
            free_cv.notify_one();
        }
    };

    // gow3: a minimized window has no pixels on Windows (0x0); keep the swapchain and skip
    // presenting until the window is restored.
    if (window.GetWidth() == 0 || window.GetHeight() == 0) {
        free_frame();
        return;
    }

#ifdef __ANDROID__
    // Upstream bloodframe state changes take effect at the next real frame.
    PollLsfgState();
#endif
    // Never take the compositor mutex on a normal GPU frame. The worker may
    // block waiting for an Android release fence. Locking here on EVERY flip
    // would reintroduce the exact PM4 CPU stall this async path removes.
    const bool resize_needed = window.GetWidth() != swapchain.GetWidth() ||
                               window.GetHeight() != swapchain.GetHeight();
#ifdef __ANDROID__
    if (mali_cpu_async) {
        const bool next_vsync = Gow3Settings::Get().vsync.load();
        if (resize_needed || next_vsync != mali_cpu_last_vsync) {
            std::scoped_lock lock{mali_cpu_swapchain_mutex};
            swapchain.UpdateVsync();
            if (resize_needed)
                swapchain.Recreate(window.GetWidth(), window.GetHeight());
            mali_cpu_last_vsync = next_vsync;
        }
    } else
#endif
    {
        swapchain.UpdateVsync();
        if (resize_needed)
            swapchain.Recreate(window.GetWidth(), window.GetHeight());
    }

#ifdef __ANDROID__
    if (lsfg && !swapchain.UsesCpuPresentation() && is_game_frame && !is_reusing_frame) {
        const vk::Extent2D extent = swapchain.GetExtent();
        SetExpectedGameSize(s32(extent.width), s32(extent.height));
        // Unlike Bloodborne, the GoW III guest can output a SHA-patched
        // 1280x720 frame into a 1840x828 or 2400x1080 Android window.
        // The imported Bloodborne condition required these sizes to match
        // exactly and silently skipped ALL frame generation on such phones.
        // Bloodframe accepts the real source frame size and SubmitToSwapchain
        // already letterboxes/blits the resulting frames to the AHB surface.
        if (frame->width > 0 && frame->height > 0 &&
            PresentWithLsfg(frame)) {
            free_frame();
            DebugState.IncFlipFrameNum();
            return;
        }
        if (!lsfg) ApplyLsfgOutputMode();
    }
#endif
#ifdef __ANDROID__
    const bool mali_perf_sample = swapchain.UsesCpuPresentation() && MaliPerfStats::SamplePresent();
    const auto mali_acquire_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                   : MaliPerfStats::TimePoint{};
#endif
    // On Mali async, the worker acquires the AHB *after* the GPU readback.
    // The PM4 thread is no longer serialized on compositor release fences.
#ifdef __ANDROID__
    const bool defer_acquire = mali_cpu_async;
#else
    constexpr bool defer_acquire = false;
#endif
    if (!defer_acquire && !swapchain.AcquireNextImage()) {
        swapchain.Recreate(window.GetWidth(), window.GetHeight());
        if (!swapchain.AcquireNextImage()) {
            LOG_WARNING(Render_Vulkan, "Skipping frame!");
            free_frame();
            return;
        }
    }

#ifdef __ANDROID__
    if (mali_cpu_async && is_reusing_frame) {
        // PrepareLastFrame may reuse the last image even when it was never
        // placed into free_queue. Do not reset its fence or staging memory
        // while an earlier async AHB job still owns it.
        std::unique_lock lock{mali_cpu_jobs_mutex};
        mali_cpu_jobs_cv.wait(lock, [&] {
            return frame->id < mali_cpu_inflight.size() &&
                   mali_cpu_inflight[frame->id] == 0;
        });
    }
#endif
    // Reset the fence only after the previous worker has finished with the
    // same frame. The worker never requeues a frame until CPU delivery ends.
    const auto reset_result = instance.GetDevice().resetFences(frame->present_done);
    ASSERT_MSG(reset_result == vk::Result::eSuccess,
               "Unexpected error resetting present done fence: {}", vk::to_string(reset_result));

#ifdef __ANDROID__
    if (swapchain.UsesCpuPresentation()) {
        if (mali_perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::AcquireAhb, mali_acquire_start);
        const auto mali_rb_setup_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                         : MaliPerfStats::TimePoint{};
        // A Mali-specific path analogous to Bachata's conservative software
        // presentation: render normally with PanVK, read the completed RGBA8
        // frame back to host-visible memory, then CPU-copy into linear gralloc.
        // This never changes the working Adreno/Turnip zero-copy path.
        const VkDeviceSize required = VkDeviceSize(frame->width) * frame->height * 4;
        ASSERT_MSG(frame->width && frame->height && required,
                   "MALI_CPU_PRESENT invalid frame dimensions");
        constexpr VkDeviceSize BatchBudget = 16ull << 20;
        const bool batch_requested = lsfg && mali_cpu_async && is_game_frame && !is_reusing_frame &&
            lsfg->Multiplier() >= 2 && lsfg->Multiplier() <= 4 &&
            required <= BatchBudget / lsfg->Multiplier();
        const VkDeviceSize wanted = batch_requested ? required * lsfg->Multiplier() : required;
        if (wanted > frame->mali_cpu_readback_size) {
            if (frame->mali_cpu_readback != VK_NULL_HANDLE) {
                // This frame is reusable only after the worker's GPU fence
                // and AHB copy finish. No device-wide idle is required.
                vmaDestroyBuffer(instance.GetAllocator(), frame->mali_cpu_readback,
                                 frame->mali_cpu_readback_allocation);
                frame->mali_cpu_readback = VK_NULL_HANDLE;
            }
            VkBufferCreateInfo buffer_ci{
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = wanted,
                .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            };
            const VmaAllocationCreateInfo allocation_ci{
                .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                         VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
                .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                // Match Bachata V3's software-present policy: fast CPU reads
                // prefer HOST_CACHED, including noncoherent types. The worker
                // already calls vmaInvalidateAllocation after the GPU fence;
                // VMA can fall back when HOST_CACHED is unavailable on Mali.
                .preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
            };
            VmaAllocationInfo allocation_info{};
            VkResult create_result =
                vmaCreateBuffer(instance.GetAllocator(), &buffer_ci, &allocation_ci,
                                &frame->mali_cpu_readback, &frame->mali_cpu_readback_allocation,
                                &allocation_info);
            if (create_result != VK_SUCCESS && wanted != required) {
                buffer_ci.size = required; // bounded memory fallback, not a new failure
                create_result = vmaCreateBuffer(instance.GetAllocator(), &buffer_ci, &allocation_ci,
                    &frame->mali_cpu_readback, &frame->mali_cpu_readback_allocation, &allocation_info);
            }
            ASSERT_MSG(create_result == VK_SUCCESS && allocation_info.pMappedData,
                       "MALI_CPU_PRESENT staging allocation failed: {}",
                       vk::to_string(vk::Result(create_result)));
            frame->mali_cpu_readback_mapped = allocation_info.pMappedData;
            frame->mali_cpu_readback_size = buffer_ci.size;
        }
        Gow3Overlay::PollMenuShortcut();
        u32 generated = 0;
        if (lsfg && mali_cpu_async && is_game_frame && !is_reusing_frame && !Gow3Overlay::Visible())
            generated = PresentMaliLsfg(frame, batch_requested && frame->mali_cpu_readback_size >= wanted);
        auto& cpu_scheduler = present_scheduler;
        const auto cmdbuf = cpu_scheduler.CommandBuffer();
        const vk::ImageSubresourceRange range{
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1,
        };
        const bool overlay = Gow3Overlay::Visible();
        vk::Image readback_image = frame->image;
        const auto transition = [&](vk::Image image, vk::ImageLayout old_layout,
                                    vk::ImageLayout new_layout, vk::AccessFlags src,
                                    vk::AccessFlags dst) {
            const vk::ImageMemoryBarrier barrier{
                .srcAccessMask = src, .dstAccessMask = dst,
                .oldLayout = old_layout, .newLayout = new_layout,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image, .subresourceRange = range,
            };
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eAllCommands, {}, {}, {}, barrier);
        };
        if (overlay) {
            // Each frame's fence protects both the original and scratch image.
            // The overlay is rendered into a fresh copy even on a host redraw.
            if (!frame->mali_overlay_frame) frame->mali_overlay_frame = std::make_unique<Frame>();
            auto* ui = frame->mali_overlay_frame.get();
            ui->id = frame->id;
            if (!ui->image || ui->width != frame->width || ui->height != frame->height ||
                ui->is_hdr != frame->is_hdr)
                RecreateFrame(ui, frame->width, frame->height);
            transition(frame->image, vk::ImageLayout::eGeneral,
                vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits::eMemoryWrite,
                vk::AccessFlagBits::eTransferRead);
            transition(ui->image, vk::ImageLayout::eUndefined,
                vk::ImageLayout::eTransferDstOptimal, {}, vk::AccessFlagBits::eTransferWrite);
            const vk::ImageSubresourceLayers layers{vk::ImageAspectFlagBits::eColor, 0, 0, 1};
            const vk::ImageCopy copy{.srcSubresource = layers, .dstSubresource = layers,
                                     .extent = {frame->width, frame->height, 1}};
            cmdbuf.copyImage(frame->image, vk::ImageLayout::eTransferSrcOptimal,
                             ui->image, vk::ImageLayout::eTransferDstOptimal, copy);
            transition(frame->image, vk::ImageLayout::eTransferSrcOptimal,
                vk::ImageLayout::eGeneral, vk::AccessFlagBits::eTransferRead,
                vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite);
            transition(ui->image, vk::ImageLayout::eTransferDstOptimal,
                vk::ImageLayout::eColorAttachmentOptimal, vk::AccessFlagBits::eTransferWrite,
                vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite);
            Gow3Overlay::Render(cmdbuf, ui->image_view, {frame->width, frame->height});
            transition(ui->image, vk::ImageLayout::eColorAttachmentOptimal,
                vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits::eColorAttachmentWrite,
                vk::AccessFlagBits::eTransferRead);
            readback_image = ui->image;
            static u64 composed = 0;
            if (++composed <= 4 || composed % 120 == 0)
                std::printf("GOW3_MALI_OVERLAY_COMPOSED count=%llu size=%ux%u\n",
                    (unsigned long long)composed, frame->width, frame->height);
        }
        const vk::ImageMemoryBarrier to_readback{
            .srcAccessMask = vk::AccessFlagBits::eMemoryWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eTransferSrcOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = frame->image, .subresourceRange = range,
        };
        if (!overlay)
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                   vk::PipelineStageFlagBits::eTransfer,
                                   {}, {}, {}, to_readback);
        const vk::BufferImageCopy region{
            .bufferOffset = 0,
            .bufferRowLength = 0, .bufferImageHeight = 0,
            .imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
            .imageOffset = {0, 0, 0},
            .imageExtent = {frame->width, frame->height, 1},
        };
        cmdbuf.copyImageToBuffer(readback_image, vk::ImageLayout::eTransferSrcOptimal,
                                 vk::Buffer{frame->mali_cpu_readback}, region);
        const vk::ImageMemoryBarrier restore_frame{
            .srcAccessMask = vk::AccessFlagBits::eTransferRead,
            .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = frame->image, .subresourceRange = range,
        };
        if (!overlay)
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                   vk::PipelineStageFlagBits::eAllCommands,
                                   {}, {}, {}, restore_frame);
        SubmitInfo cpu_info{};
        // This command buffer only reads the prepared Vulkan frame. Its
        // ready timeline orders any guest uploads used to produce that frame.
        cpu_info.uses_guest_host_copies = false;
        cpu_info.AddWait(frame->ready_semaphore, frame->ready_tick);
        cpu_info.AddSignal(frame->present_done);
        if (mali_perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::ReadbackSetup, mali_rb_setup_start);
        const auto mali_submit_start = mali_perf_sample ? MaliPerfStats::Clock::now()
                                                       : MaliPerfStats::TimePoint{};
        const u64 output_group_tick = cpu_scheduler.CurrentTick();
        cpu_scheduler.Flush(cpu_info);
        if (generated && lsfg && lsfg->UsesHostOutputGroup())
            lsfg->HostOutputGroupSubmitted(output_group_tick);
        if (mali_perf_sample)
            MaliPerfStats::Record(MaliPerfStats::Stage::ReadbackSubmit, mali_submit_start);
        const MaliCpuPresentJob job{
            frame, is_reusing_frame, is_game_frame, mali_perf_sample,
            mali_perf_sample ? MaliPerfStats::Clock::now() : MaliPerfStats::TimePoint{}, generated };
        if (mali_cpu_async) {
            {
                std::scoped_lock lock{mali_cpu_jobs_mutex};
                ASSERT_MSG(frame->id < mali_cpu_inflight.size(),
                           "Mali frame ID {} exceeds readback slots", frame->id);
                ++mali_cpu_inflight[frame->id];
                mali_cpu_jobs.push_back(job);
            }
            mali_cpu_jobs_cv.notify_one();
            if (!is_reusing_frame && is_game_frame) DebugState.IncFlipFrameNum();
        } else {
            CompleteMaliCpuPresentation(job);
            ReturnMaliCpuFrame(frame);
        }
        return;
    }
#endif

    // gow3: the game frame is blitted (letterboxed) straight into the swapchain image.
    const vk::Image swapchain_image = swapchain.Image();
    auto& scheduler = present_scheduler;
    const auto cmdbuf = scheduler.CommandBuffer();

    const auto acquire_queues = swapchain.AcquireQueues();
    const auto release_queues = swapchain.ReleaseQueues();
    if (EmulatorSettings.IsVkHostMarkersEnabled()) {
        cmdbuf.beginDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT{
            .pLabelName = "Present",
        });
    }

    {
        const vk::Extent2D extent = swapchain.GetExtent();
        SetExpectedGameSize(s32(extent.width), s32(extent.height));
        const vk::ImageSubresourceRange color_range{
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS,
        };
        const std::array pre_barriers{
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eNone,
                .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
                .oldLayout = vk::ImageLayout::eUndefined,
                .newLayout = vk::ImageLayout::eTransferDstOptimal,
                .srcQueueFamilyIndex = acquire_queues.first,
                .dstQueueFamilyIndex = acquire_queues.second,
                .image = swapchain_image,
                .subresourceRange = color_range,
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask = vk::AccessFlagBits::eTransferRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eTransferSrcOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = frame->image,
                .subresourceRange = color_range,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                               vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlagBits::eByRegion,
                               {}, {}, pre_barriers);
        const vk::ClearColorValue black{std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}};
        cmdbuf.clearColorImage(swapchain_image, vk::ImageLayout::eTransferDstOptimal, black, color_range);
        const vk::MemoryBarrier clear_done{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, clear_done, {}, {});
        cmdbuf.blitImage(frame->image, vk::ImageLayout::eTransferSrcOptimal, swapchain_image,
                         vk::ImageLayout::eTransferDstOptimal,
                         MakeImageBlitFit(frame->width, frame->height, extent.width, extent.height),
                         vk::Filter::eLinear);
        // gow3: the settings menu / FPS counter over the frame, at display resolution.
        const bool overlay = Gow3Overlay::Visible();
        const std::array post_barriers{
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = overlay ? vk::AccessFlagBits::eColorAttachmentRead |
                                               vk::AccessFlagBits::eColorAttachmentWrite
                                         : vk::AccessFlagBits::eNone,
                .oldLayout = vk::ImageLayout::eTransferDstOptimal,
                .newLayout = overlay ? vk::ImageLayout::eColorAttachmentOptimal
                                     : swapchain.PresentLayout(),
                .srcQueueFamilyIndex = overlay ? VK_QUEUE_FAMILY_IGNORED : release_queues.first,
                .dstQueueFamilyIndex = overlay ? VK_QUEUE_FAMILY_IGNORED : release_queues.second,
                .image = swapchain_image,
                .subresourceRange = color_range,
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eTransferRead,
                .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = frame->image,
                .subresourceRange = color_range,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eAllCommands,
                               vk::DependencyFlagBits::eByRegion, {}, {}, post_barriers);
        if (overlay) {
            Gow3Overlay::Render(cmdbuf, swapchain.ImageView(), extent);
            const vk::ImageMemoryBarrier to_present{
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask = vk::AccessFlagBits::eNone,
                .oldLayout = vk::ImageLayout::eColorAttachmentOptimal,
                .newLayout = swapchain.PresentLayout(),
                .srcQueueFamilyIndex = release_queues.first,
                .dstQueueFamilyIndex = release_queues.second,
                .image = swapchain_image,
                .subresourceRange = color_range,
            };
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                   vk::PipelineStageFlagBits::eBottomOfPipe,
                                   vk::DependencyFlagBits::eByRegion, {}, {}, to_present);
        }
    }
    if (EmulatorSettings.IsVkHostMarkersEnabled()) {
        cmdbuf.endDebugUtilsLabelEXT();
    }

    // Flush vulkan commands.

    SubmitInfo info{};
    AddImageAcquiredWait(info, swapchain.GetImageAcquiredSemaphore());
    info.AddWait(frame->ready_semaphore, frame->ready_tick);
    info.AddSignal(swapchain.GetPresentReadySemaphore());
    info.AddSignal(frame->present_done);
    scheduler.Flush(info);
    // Flush submitted the present-ready signal synchronously; no GPU completion wait.

    // Present to swapchain.
    {
        std::scoped_lock submit_lock{Scheduler::submit_mutex};
        if (!swapchain.Present() && window.GetWidth() != 0 && window.GetHeight() != 0) {
            swapchain.Recreate(window.GetWidth(), window.GetHeight());
        }
    }

    free_frame();
    if (!is_reusing_frame && is_game_frame) {
        DebugState.IncFlipFrameNum();
    }
}

#ifdef __ANDROID__
// ---- 帧生成（change add-native-frame-generation；结构对齐 BB，适配 gow3 的单体 Present）----

void Presenter::PollLsfgState() {
    Gow3LsfgState::State next;
    if (!lsfg_watch.Poll(next)) {
        WriteLsfgStats();
        return; // 无变化
    }
    if (next == lsfg_requested && (lsfg || !next.On())) {
        WriteLsfgStats();
        return; // 状态没变（或引擎该在而不在的请求已应用过）
    }
    ApplyLsfgState(next);
}

void Presenter::WriteLsfgStats() {
    const auto generated = mali_generated_presented.exchange(0, std::memory_order_relaxed);
    if (lsfg) lsfg->RecordMaliPresented(generated);
    const char* state_path = Gow3LsfgState::FilePath();
    if (!state_path || !*state_path) return; // env 未设（env-only 运行）：无遥测
    const auto now = std::chrono::steady_clock::now();
    const bool active = lsfg != nullptr;
    if (active) {
        if (now - lsfg_stats_ts < std::chrono::seconds(1)) return;
        lsfg_stats_ts = now;
        double src = 0, pres = 0;
        if (!lsfg->Rates(&src, &pres)) return; // 首窗未满：下个周期再写
        std::string path = state_path;
        path = path.substr(0, path.rfind('/') + 1) + "framegen.stats"; // 与 app 侧 FrameGenSettings.STATS_FILE_NAME 一致
        std::string tmp = path + ".tmp";
        std::FILE* f = std::fopen(tmp.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "source_fps=%.1f\npresented_fps=%.1f\nmultiplier=%u\n",
                     src, pres, lsfg->Multiplier());
        std::fclose(f);
        std::rename(tmp.c_str(), path.c_str());
        lsfg_stats_active = true;
        lsfg_stats_cleared = false; // 引擎激活：下次关闭需再清一次
    } else if (!lsfg_stats_cleared) {
        // 关闭/引擎失败/从未激活：清零一次，HUD 回单一帧率（spec 语义）。不依赖本会话
        // 是否曾激活——上一会话残留的 framegen.stats（倍率≥2）也必须在此被清掉，
        // 否则 HUD 会把它当成实时插帧遥测显示「LSFG Nx」。
        std::string path = state_path;
        path = path.substr(0, path.rfind('/') + 1) + "framegen.stats";
        std::string tmp = path + ".tmp";
        std::FILE* f = std::fopen(tmp.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "source_fps=0\npresented_fps=0\nmultiplier=0\n");
        std::fclose(f);
        std::rename(tmp.c_str(), path.c_str());
        lsfg_stats_active = false;
        lsfg_stats_cleared = true; // 本会话只清一次：之后每帧只有布尔判断，无 I/O
    }
}

void Presenter::ApplyLsfgState(const Gow3LsfgState::State& next) {
    if (mali_cpu_async) DrainMaliPresentJobs();
    mali_generated_presented.store(0, std::memory_order_relaxed);
    lsfg_requested = next;
    // 帧边界：本函数跑在 present 线程两帧之间，没有循环持有的缓冲。引擎的 flow
    // scale/模型/生成帧数在启动时固定——任何“开”态变化都是重建 Lsfg：旧的等最后
    // 一批完成并析构，新的在下一个真实帧建上下文（头几帧只填时域历史）。
    lsfg.reset();
    if (next.On()) {
        lsfg = Lsfg::Create(instance, next);
    }
    // 交换链跟随实际运行的东西：倍率决定缓冲数，帧生成要求 FIFO——仅在开启时。
    ApplyLsfgOutputMode();
    if (lsfg) {
        LOG_INFO(Render_Vulkan, "LSFG: now x{}, flow {:.2f}, performance {}, fp16 {}",
                 next.multiplier, next.flow, next.performance ? 1 : 0, next.fp16 ? 1 : 0);
    } else {
        LOG_INFO(Render_Vulkan, "LSFG: off");
    }
}

void Presenter::ApplyLsfgOutputMode() {
    if (!swapchain.UsesCpuPresentation())
        swapchain.SetFrameGeneration(lsfg ? lsfg->Multiplier() : 0);
    ApplyFramesCap();
}

void Presenter::ApplyFramesCap() {
    frames_cap.store(lsfg && !swapchain.UsesCpuPresentation() ? lsfg->FramesCap() : 0, std::memory_order_relaxed);
    free_cv.notify_all();
}

void Presenter::DrainMaliPresentJobs() {
    std::unique_lock lock{mali_cpu_jobs_mutex};
    mali_cpu_jobs_cv.wait(lock, [&] {
        return std::all_of(mali_cpu_inflight.begin(), mali_cpu_inflight.end(),
                           [](u32 n) { return n == 0; });
    });
}

u32 Presenter::PresentMaliLsfg(Frame* frame, bool batch) {
    // The batched path hands the entire frame group to the existing FIFO
    // worker. Only the low-memory fallback needs to drain earlier presents.
    if (!batch) DrainMaliPresentJobs();
    const int generated = lsfg->ProcessFrame(present_scheduler, frame->image, frame->width,
        frame->height, frame->ready_semaphore, frame->ready_tick);
    if (generated < 0) {
        DrainMaliPresentJobs();
        mali_generated_presented.store(0, std::memory_order_relaxed);
        lsfg.reset();
        ApplyLsfgOutputMode();
        return 0; // The caller still submits the original frame.
    }
    const vk::ImageSubresourceRange range{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    const VkDeviceSize bytes = VkDeviceSize(frame->width) * frame->height * 4;
    vk::BufferImageCopy region{
        .imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
        .imageExtent = {frame->width, frame->height, 1},
    };
    for (int i = 0; i < generated; ++i) {
        region.bufferOffset = batch ? bytes * (i + 1) : 0;
        const auto& output = lsfg->GetOutput(i);
        const auto cmd = present_scheduler.CommandBuffer();
        const vk::ImageMemoryBarrier acquire{
            .srcAccessMask = vk::AccessFlagBits::eNone,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eTransferSrcOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .dstQueueFamilyIndex = instance.GetGraphicsQueueFamilyIndex(),
            .image = output.image, .subresourceRange = range,
        };
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
            vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, acquire);
        cmd.copyImageToBuffer(output.image, vk::ImageLayout::eTransferSrcOptimal,
                              vk::Buffer{frame->mali_cpu_readback}, region);
        const vk::ImageMemoryBarrier release{
            .srcAccessMask = vk::AccessFlagBits::eTransferRead,
            .dstAccessMask = vk::AccessFlagBits::eNone,
            .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = instance.GetGraphicsQueueFamilyIndex(),
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .image = output.image, .subresourceRange = range,
        };
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eBottomOfPipe, {}, {}, {}, release);
        if (batch && lsfg->UsesHostOutputGroup()) {
            // Host-sync completed the external compute work. All generated
            // regions are disjoint and the output ownership releases are
            // recorded in the same command buffer as the real-frame copy.
            // Its one timeline/fence retires the complete group.
            ASSERT_MSG(!output.wait && !output.done,
                       "Mali grouped output unexpectedly requires a separate signal");
            continue;
        }
        SubmitInfo info{};
        info.uses_guest_host_copies = false;
        if (output.wait) info.AddWait(output.wait);
        // Host-synchronized RGBA8: the engine's own output fence is
        // independent of the real frame's present_done fence. Signal it
        // only after the generated image is returned to EXTERNAL.
        if (output.done) {
            const auto reset = instance.GetDevice().resetFences(output.done);
            ASSERT_MSG(reset == vk::Result::eSuccess, "Bloodframe output fence reset failed");
            info.AddSignal(output.done);
        }
        const u64 tick = present_scheduler.CurrentTick();
        present_scheduler.Flush(info);
        if (lsfg->Chained()) lsfg->OutputSubmitted(i, tick);
        if (batch) continue; // real-frame fence orders the entire group
        present_scheduler.Wait(tick);
        if (vmaInvalidateAllocation(instance.GetAllocator(), frame->mali_cpu_readback_allocation,
                                    0, bytes) != VK_SUCCESS) continue;
        std::scoped_lock lock{mali_cpu_swapchain_mutex};
        if (swapchain.AcquireNextImage() &&
            swapchain.PresentCpuPixels(static_cast<const u8*>(frame->mali_cpu_readback_mapped),
                                       frame->width, frame->height, 0, false, 0)) {
            lsfg->RecordMaliPresented();
        }
    }
    return batch ? static_cast<u32>(generated) : 0;
}

bool Presenter::PresentWithLsfg(Frame* frame) {
    // Keep the present_done fence SIGNALED until we have actually acquired
    // a buffer for the real frame. If Bloodframe fails, or the compositor
    // offers no buffer, GetRenderFrame must not wait forever on an unsignaled
    // fence that was never submitted.
    using Clock = std::chrono::steady_clock;
    // gow3：Flush 在本线程同步提交（vkQueueSubmit 返回后才返回），无需 BB 的
    // WaitSubmitted(tick) 守卫（其 recording 线程异步提交才有此需求；gow3 的无参
    // WaitSubmitted 是 GPU 完成等待，会无谓卡流水线——见 vk_presenter 旧注释）。
    const int generated =
        lsfg->ProcessFrame(present_scheduler, frame->image, frame->width, frame->height,
                           frame->ready_semaphore, frame->ready_tick);
    if (generated < 0) {
        lsfg.reset(); // 本次运行内关闭（日志有原因）：本帧走常规路径
        return false;
    }
    // 每帧一次性全部入队，各写各的缓冲：生成帧按序，然后真实帧。只有交付给 app
    // 的节奏被拉开。
    const u32 buffer_set = swapchain.Generation();
    const auto base = Clock::now(); // 突发交付的节拍起点
    u32 handed = 0;
    for (int i = 0; i < generated; ++i) {
        const Lsfg::Output& output = lsfg->GetOutput(i);
        // 生成帧来自外部（EXTERNAL）队列族、GENERAL 布局：blit 进交换链缓冲时按
        // 外部来源取所有权，并等待该帧的 sync file（经 AddWait 的时间线信号量）。
        if (!swapchain.AcquireNextImage()) {
            break; // 没有缓冲：本循环其余生成帧不显示
        }
        const vk::Image dst = swapchain.Image();
        const vk::Extent2D extent = swapchain.GetExtent();
        auto& scheduler = present_scheduler;
        const auto cmdbuf = scheduler.CommandBuffer();
        const vk::ImageSubresourceRange color_range{
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS,
        };
        const auto [acquire_src, acquire_dst] = swapchain.AcquireQueues();
        // 引擎输出图的所有权在 VK_QUEUE_FAMILY_EXTERNAL（引擎侧交接，见 gow3_lsfg.cpp）；
        // FOREIGN 是 app↔game 的 AHB 交接语义，别混用。
        const std::array pre_barriers{
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eNone,
                .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
                .oldLayout = swapchain.PresentLayout(),
                .newLayout = vk::ImageLayout::eTransferDstOptimal,
                .srcQueueFamilyIndex = acquire_src,
                .dstQueueFamilyIndex = acquire_dst,
                .image = dst,
                .subresourceRange = color_range,
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask = vk::AccessFlagBits::eTransferRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eTransferSrcOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
                .dstQueueFamilyIndex = instance.GetGraphicsQueueFamilyIndex(),
                .image = output.image,
                .subresourceRange = color_range,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                               vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, {}, {}, pre_barriers);
        cmdbuf.blitImage(output.image, vk::ImageLayout::eTransferSrcOptimal, dst,
                         vk::ImageLayout::eTransferDstOptimal,
                         MakeImageBlitFit(frame->width, frame->height, extent.width, extent.height),
                         vk::Filter::eLinear);
        const auto [release_src, release_dst] = swapchain.ReleaseQueues();
        const vk::ImageMemoryBarrier to_present{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eNone,
            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
            .newLayout = swapchain.PresentLayout(),
            .srcQueueFamilyIndex = release_src,
            .dstQueueFamilyIndex = release_dst,
            .image = dst,
            .subresourceRange = color_range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eBottomOfPipe,
                               vk::DependencyFlagBits::eByRegion, {}, {}, to_present);
        // Return the generated image to Bloodframe in GENERAL layout.
        // It was transitioned from GENERAL -> TRANSFER_SRC in pre_barriers.
        // Releasing it with oldLayout=GENERAL was INVALID and could cause
        // Adreno rendering corruption or a VK_ERROR_DEVICE_LOST.
        const vk::ImageMemoryBarrier output_release{
            .srcAccessMask = vk::AccessFlagBits::eTransferRead,
            .dstAccessMask = vk::AccessFlagBits::eNone,
            .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = instance.GetGraphicsQueueFamilyIndex(),
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .image = output.image,
            .subresourceRange = color_range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                               vk::PipelineStageFlagBits::eBottomOfPipe,
                               vk::DependencyFlagBits::eByRegion, {}, {}, output_release);
        // 交付节奏：第一个生成帧立即上，后续生成帧按 spacing 依次拉开（真实帧最后）。
        // 放在 present 之前而非循环末尾——睡在交付前只影响展示节拍；堆在末尾会
        // 在 frames_cap 下白白压低源帧率。
        if (lsfg->Paced() && i > 0) {
            const double spacing_ms =
                std::clamp(lsfg->FrameIntervalMs() / double(generated + 1), 2.0, 60.0);
            std::this_thread::sleep_until(base + std::chrono::microseconds(
                                                        s64(spacing_ms * 1000.0 * u64(i))));
        }
        SubmitInfo info{};
        // app 的 release fence（导入为本缓冲的 acquire 信号量）：合成器可能仍在读
        // 该缓冲——不等待就是覆写竞态。null（首用无 fence）被 AddWait 丢弃。
        AddImageAcquiredWait(info, swapchain.GetImageAcquiredSemaphore());
        if (output.wait) {
            info.AddWait(output.wait);
        }
        info.AddSignal(swapchain.GetPresentReadySemaphore());
        if (output.done) {
            info.AddSignal(output.done);
        }
        scheduler.Flush(info);
        lsfg->OutputSubmitted(u32(i), scheduler.CurrentTick());
        {
            std::scoped_lock submit_lock{Scheduler::submit_mutex};
            swapchain.Present(); // 交给 app（该缓冲被扣住直到 RELEASE）
        }
        ++handed;
    }
    // 真实帧：走常规 blit 路径进它已 acquire 的缓冲（Present() 主体的剩余部分在此
    // 不可复用——它已过 acquire 点，因此这里把真实帧也按同一路径交付）。
    if (!swapchain.AcquireNextImage()) {
        // The real frame was copied to the input AHB by ProcessFrame.
        // Wait for that copy before returning this frame to the free pool,
        // since there will be no present_done fence submission this cycle.
        present_scheduler.Wait(present_scheduler.CurrentTick() - 1);
        std::printf("Bloodframe: no output buffer for real frame; source copy drained\n");
        return true;
    }
    {
        const vk::Image dst = swapchain.Image();
        const vk::Extent2D extent = swapchain.GetExtent();
        auto& scheduler = present_scheduler;
        const auto cmdbuf = scheduler.CommandBuffer();
        const vk::ImageSubresourceRange color_range{
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS,
        };
        const auto [acquire_src, acquire_dst] = swapchain.AcquireQueues();
        const std::array pre_barriers{
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eNone,
                .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
                .oldLayout = swapchain.PresentLayout(),
                .newLayout = vk::ImageLayout::eTransferDstOptimal,
                .srcQueueFamilyIndex = acquire_src,
                .dstQueueFamilyIndex = acquire_dst,
                .image = dst,
                .subresourceRange = color_range,
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask = vk::AccessFlagBits::eTransferRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eTransferSrcOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = frame->image,
                .subresourceRange = color_range,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                               vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, {}, {}, pre_barriers);
        const vk::ClearColorValue black{std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}};
        cmdbuf.clearColorImage(dst, vk::ImageLayout::eTransferDstOptimal, black, color_range);
        const vk::MemoryBarrier clear_done{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, clear_done, {}, {});
        cmdbuf.blitImage(frame->image, vk::ImageLayout::eTransferSrcOptimal, dst,
                         vk::ImageLayout::eTransferDstOptimal,
                         MakeImageBlitFit(frame->width, frame->height, extent.width, extent.height),
                         vk::Filter::eLinear);
        // 游戏内设置菜单叠加层与直通路径一致（显示分辨率）。
        const bool overlay = Gow3Overlay::Visible();
        const std::array post_barriers{
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = overlay ? vk::AccessFlagBits::eColorAttachmentRead |
                                               vk::AccessFlagBits::eColorAttachmentWrite
                                         : vk::AccessFlagBits::eNone,
                .oldLayout = vk::ImageLayout::eTransferDstOptimal,
                .newLayout = overlay ? vk::ImageLayout::eColorAttachmentOptimal
                                     : swapchain.PresentLayout(),
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst,
                .subresourceRange = color_range,
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eTransferRead,
                .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = frame->image,
                .subresourceRange = color_range,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eAllCommands,
                               vk::DependencyFlagBits::eByRegion, {}, {}, post_barriers);
        if (overlay) {
            Gow3Overlay::Render(cmdbuf, swapchain.ImageView(), extent);
            const auto [release_src, release_dst] = swapchain.ReleaseQueues();
            const vk::ImageMemoryBarrier to_present{
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask = vk::AccessFlagBits::eNone,
                .oldLayout = vk::ImageLayout::eColorAttachmentOptimal,
                .newLayout = swapchain.PresentLayout(),
                .srcQueueFamilyIndex = release_src,
                .dstQueueFamilyIndex = release_dst,
                .image = dst,
                .subresourceRange = color_range,
            };
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                   vk::PipelineStageFlagBits::eBottomOfPipe,
                                   vk::DependencyFlagBits::eByRegion, {}, {}, to_present);
        } else {
            const auto [release_src, release_dst] = swapchain.ReleaseQueues();
            if (release_src != release_dst) {
                const vk::ImageMemoryBarrier hand_over{
                    .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                    .dstAccessMask = vk::AccessFlagBits::eNone,
                    .oldLayout = swapchain.PresentLayout(),
                    .newLayout = swapchain.PresentLayout(),
                    .srcQueueFamilyIndex = release_src,
                    .dstQueueFamilyIndex = release_dst,
                    .image = dst,
                    .subresourceRange = color_range,
                };
                cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                       vk::PipelineStageFlagBits::eAllCommands,
                                       vk::DependencyFlagBits::eByRegion, {}, {}, hand_over);
            }
        }
        SubmitInfo info{};
        AddImageAcquiredWait(info, swapchain.GetImageAcquiredSemaphore());
        info.AddWait(frame->ready_semaphore, frame->ready_tick);
        info.AddSignal(swapchain.GetPresentReadySemaphore());
        // Only reset the fence once its signaling submission is guaranteed
        // to happen. The prior frame is already completed before reuse.
        const auto reset_result = instance.GetDevice().resetFences(frame->present_done);
        ASSERT_MSG(reset_result == vk::Result::eSuccess,
                   "Unexpected reset of LSFG present fence: {}", vk::to_string(reset_result));
        info.AddSignal(frame->present_done);
        scheduler.Flush(info);
        // Preserve Daedalus Bionic sync-fd submission semantics; no CPU-side
        // completion wait here (unlike upstream's older path).
        swapchain.Present();
        ++handed;
    }
    if (swapchain.Generation() != buffer_set) {
        return true; // 中途缓冲换代：本循环已交付的帧随旧代作废
    }
    return true;
}
#endif // __ANDROID__


Frame* Presenter::GetRenderFrame(bool from_guest_flip) {
    // EOP flips may originate from the GPU thread OR its recording/IRQ callback.
    // Neither should block on a present fence that depends on later GPU work.
    // This is enabled only for PanVK, and never for host redraw/blank presents.
    const char* panvk = std::getenv("GOW3_VIDEOOUT_LABEL_RETIRE");
    const bool nonblock = panvk && panvk[0] == '1' && from_guest_flip;
    const auto note_skip = [&](const char* reason) {
        if (!nonblock) return;
        static std::atomic<u64> rejected{0};
        const u64 count = rejected.fetch_add(1, std::memory_order_relaxed) + 1;
        if (count <= 8 || count % 120 == 0) {
            LOG_WARNING(Render_Vulkan,
                        "GOW3_MALI_VIDEOOUT_SKIP reason={} total={} -- retry next vblank",
                        reason, count);
        }
    };
    Frame* frame;
    {
        std::unique_lock lock{free_mutex};
        const auto available = [this] {
#ifdef __ANDROID__
            const u32 cap = frames_cap.load(std::memory_order_relaxed);
            return !free_queue.empty() &&
                   (cap == 0 || present_frames.size() - free_queue.size() < cap);
#else
            return !free_queue.empty();
#endif
        };
        if (nonblock) {
            if (!available()) {
                note_skip("no_free_present_frame");
                return nullptr;
            }
        } else {
            free_cv.wait(lock, available);
        }
        LOG_DEBUG(Render_Vulkan, "Got render frame, remaining {}", free_queue.size() - 1);

        // Take the frame from the queue
        frame = free_queue.front();
        free_queue.pop();
#ifdef __ANDROID__
        if (swapchain.UsesCpuPresentation() && last_submit_frame.load() == frame)
            last_submit_frame.store(nullptr, std::memory_order_release);
#endif
    }

    const vk::Device device = instance.GetDevice();
    vk::Result result{};

    const auto wait = [&]() {
        // 1ms poll on the PanVK GPU PM4 thread instead of an infinite wait.
        const u64 timeout = nonblock ? 1'000'000ull : std::numeric_limits<u64>::max();
        result = device.waitForFences(frame->present_done, false, timeout);
        return result;
    };

    // Wait for the presentation to be finished so all frame resources are free
    while (wait() != vk::Result::eSuccess) {
        if (result != vk::Result::eTimeout) {
            present_scheduler.GetWorkSemaphore()->DumpSubmissionHistory(
                present_scheduler.GetWorkSemaphore()->KnownGpuTick() + 1);
            ASSERT_MSG(false, "Presentation fence wait failed: {}", vk::to_string(result));
        }
        // Retry if the waiting times out
        if (result == vk::Result::eTimeout) {
            if (nonblock) {
                // Frame was popped but its present fence is still in flight.
                // Return it to the pool; the EOP request retries next vblank.
                std::scoped_lock lock{free_mutex};
                free_queue.push(frame);
                free_cv.notify_one();
                note_skip("present_fence_busy");
                return nullptr;
            }
            continue;
        }
    }

    frame->mali_capture_frame = 0;
    frame->mali_trace_flip = 0;
    frame->mali_trace_guest_address = 0;
    frame->mali_trace_source_uid = 0;
    if (frame->width != expected_frame_width || frame->height != expected_frame_height ||
        frame->is_hdr != swapchain.GetHDR()) {
        RecreateFrame(frame, expected_frame_width, expected_frame_height);
    }

    return frame;
}

void Presenter::SetExpectedGameSize(s32 width, s32 height) {
    if (width <= 0 || height <= 0) {
        return; // no surface (minimized window): keep the last frame size
    }
    const float ratio = (float)width / (float)height;

    expected_frame_height = height;
    expected_frame_width = width;
    if (ratio > expected_ratio) {
        expected_frame_width = static_cast<s32>(height * expected_ratio);
    } else {
        expected_frame_height = static_cast<s32>(width / expected_ratio);
    }
}

} // namespace Vulkan
