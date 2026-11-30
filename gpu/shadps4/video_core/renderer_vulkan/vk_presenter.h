// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <deque>
#include <atomic>
#include <chrono>

#include <condition_variable>
#include <mutex>
#include <memory>
#include <thread>

#include "core/libraries/videoout/buffer.h"
#include "video_core/renderer_vulkan/host_passes/fsr_pass.h"
#include "video_core/renderer_vulkan/host_passes/pp_pass.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#ifdef __ANDROID__
#include "gow3_lsfg_state.h"
#endif
#include "video_core/texture_cache/texture_cache.h"

namespace Frontend {
class WindowSDL;
}

namespace AmdGpu {
struct Liverpool;
}

namespace Vulkan {

struct Frame {
    u32 width;
    u32 height;
    VmaAllocation allocation;
    vk::Image image;
    vk::ImageView image_view;
    vk::Fence present_done;
    vk::Semaphore ready_semaphore;
    u64 ready_tick;
    bool is_hdr{false};
    u32 mali_capture_frame{}; ///< Correlates guest/post/CPU/AHB snapshots on PanVK.
    u64 mali_trace_flip{}; ///< Accepted guest flip sequence; 0 for blank/UI-only frames.
    u64 mali_trace_guest_address{};
    u64 mali_trace_source_uid{}; ///< 0 means post/upscaled image, not direct texture cache.
    u64 mali_black_guest_address{}, mali_black_source_uid{};
    u32 mali_black_input_width{}, mali_black_input_height{};
#ifdef __ANDROID__
    // Per-frame staging: independent GPU readbacks can overlap CPU AHB display.
    VkBuffer mali_cpu_readback{VK_NULL_HANDLE};
    VmaAllocation mali_cpu_readback_allocation{};
    void* mali_cpu_readback_mapped{};
    VkDeviceSize mali_cpu_readback_size{};
    // Separate UI composition target; never modify the reusable game frame.
    std::unique_ptr<Frame> mali_overlay_frame;
#endif
    u8 id{};

};

enum SchedulerType {
    Draw,
    Present,
    CpuFlip,
};

class Rasterizer;
#ifdef __ANDROID__
class Lsfg;
#endif

class Presenter {
public:
    Presenter(Frontend::WindowSDL& window, AmdGpu::Liverpool* liverpool);
    ~Presenter();

    HostPasses::PostProcessingPass::Settings& GetPPSettingsRef() {
        return pp_settings;
    }

    HostPasses::FsrPass::Settings& GetFsrSettingsRef() {
        return fsr_settings;
    }

    Frontend::WindowSDL& GetWindow() const {
        return window;
    }

    Rasterizer& GetRasterizer() const {
        return *rasterizer.get();
    }

    bool IsHDRSupported() const {
        return swapchain.HasHDR();
    }

    void SetHDR(bool enable) {
        if (!IsHDRSupported()) {
            return;
        }
        swapchain.SetHDR(enable);
        pp_settings.hdr = enable ? 1 : 0;
    }

    VideoCore::Image& RegisterVideoOutSurface(
        const Libraries::VideoOut::BufferAttributeGroup& attribute, VAddr cpu_address) {
        vo_buffers_addr.emplace_back(cpu_address);
        auto desc = VideoCore::TextureCache::ImageDesc{attribute, cpu_address};
        const auto image_id = texture_cache.FindImage(desc);
        auto& image = texture_cache.GetImage(image_id);
        image.usage.vo_surface = 1u;
        return image;
    }

    bool IsVideoOutSurface(const AmdGpu::ColorBuffer& color_buffer) const;

    Frame* PrepareFrame(const Libraries::VideoOut::BufferAttributeGroup& attribute,
                        VAddr cpu_address);

    Frame* PrepareBlankFrame(bool present_thread);

    void Present(Frame* frame, bool is_reusing_frame = false, bool is_game_frame = true);
    /// gow3: a black frame with the loading screen (Gow3Overlay::SetLoading) only.
    void PresentLoadingFrame();
    Frame* PrepareLastFrame();

private:
    Frame* GetRenderFrame(bool from_guest_flip = false);

    void RecreateFrame(Frame* frame, u32 width, u32 height);

#ifdef __ANDROID__
    struct MaliCpuPresentJob {
        Frame* frame{};
        bool is_reusing_frame{};
        bool is_game_frame{};
        bool perf_sample{};
        std::chrono::steady_clock::time_point queued_at{};
        u32 generated{};
    };
    void CompleteMaliCpuPresentation(const MaliCpuPresentJob& job);
    void ReturnMaliCpuFrame(Frame* frame);
    void MaliCpuPresentWorker(std::stop_token stop_token);
    void PollLsfgState();
    void ApplyLsfgState(const Gow3LsfgState::State& next);
    void ApplyLsfgOutputMode();
    void ApplyFramesCap();
    bool PresentWithLsfg(Frame* frame);
    u32 PresentMaliLsfg(Frame* frame, bool batch);
    void DrainMaliPresentJobs();
    void WriteLsfgStats();
#endif
    void SetExpectedGameSize(s32 width, s32 height);

private:
    float expected_ratio{1920.0 / 1080.0f};
    u32 expected_frame_width{1920};
    u32 expected_frame_height{1080};

    Frontend::WindowSDL& window;
    Instance instance;
    HostPasses::FsrPass fsr_pass;
    HostPasses::FsrPass::Settings fsr_settings{};
    HostPasses::PostProcessingPass::Settings pp_settings{};
    AmdGpu::Liverpool* liverpool;
    Scheduler draw_scheduler;
    std::deque<u64> recent_frame_ticks; ///< gow3: GOW3_FRAMES_AHEAD bound (PrepareFrame)
    Scheduler present_scheduler;
    Scheduler flip_scheduler;
    // Destroy the post-process descriptor pool before the present scheduler
    // (its GPU-tick semaphore must remain alive until pool retirement).
    HostPasses::PostProcessingPass pp_pass;
#ifdef __ANDROID__
    Gow3LsfgState::State lsfg_requested{Gow3LsfgState::Initial()};
    Gow3LsfgState::Watcher lsfg_watch{lsfg_requested};
    std::unique_ptr<Lsfg> lsfg;
    bool mali_cpu_async{};
    bool mali_cpu_last_vsync{};
    std::mutex mali_cpu_jobs_mutex;
    std::condition_variable mali_cpu_jobs_cv;
    std::deque<MaliCpuPresentJob> mali_cpu_jobs;
    // All async queued/running uses of the same Frame are guarded here.
    // A host redraw may reuse the last image without checking free_queue.
    std::array<u32, 8> mali_cpu_inflight{};
    std::atomic<u32> mali_generated_presented{0};
    std::jthread mali_cpu_worker;
    // AHB state must not be modified by resize and the CPU-present worker concurrently.
    std::mutex mali_cpu_swapchain_mutex;
    // The present thread reports when the GPU finally produced visible RGB.
    // Capture the next accepted guest frame at each of the three pipeline stages.
    std::atomic<bool> mali_capture_first_content{false};
    std::atomic<u32> frames_cap{0};
    std::chrono::steady_clock::time_point lsfg_stats_ts{};
    bool lsfg_stats_active{false};
    bool lsfg_stats_cleared{false};
#endif
    Swapchain swapchain;
    Runtime runtime;
    std::unique_ptr<Rasterizer> rasterizer;
    VideoCore::TextureCache& texture_cache;
    vk::UniqueCommandPool command_pool;
    std::vector<Frame> present_frames;
    std::queue<Frame*> free_queue;
    std::atomic<Frame*> last_submit_frame{nullptr};
    std::mutex free_mutex;
    std::condition_variable free_cv;
    std::condition_variable_any frame_cv;
    std::vector<VAddr> vo_buffers_addr;
};

} // namespace Vulkan
