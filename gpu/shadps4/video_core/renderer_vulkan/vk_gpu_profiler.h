// SPDX-License-Identifier: GPL-2.0-or-later
// gow3: GOW3_GPU_PROFILE=1 — GPU time per render pass, dispatch and upscaler run. A timestamp is
// written where each of them starts (and at the frame end); the time to the next timestamp is
// charged to its label, barriers and copies recorded in between included. Results are read four
// frames later and printed every 5 s: GPU ms per frame by label.

#pragma once

#include <array>
#include <chrono>
#include <map>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/types.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace Vulkan {

class Instance;
class Scheduler;

class GpuProfiler {
public:
    /// The profiler when GOW3_GPU_PROFILE=1, else null.
    static GpuProfiler* Get() noexcept {
        return instance_ptr;
    }
    static void Init(const Instance& instance, Scheduler& scheduler);
    bool Capturing() const noexcept { return !sampled || sample_active; }

    /// Starts a segment labelled `key`; `describe` names it the first time the key is seen.
    template <typename Describe>
    void Mark(u64 key, Describe&& describe) {
        if (!Capturing()) return;
        if (!described.contains(key)) {
            described.emplace(key, describe());
        }
        WriteTimestamp(key);
    }

    // CPU-side census: no draw-level Vulkan timestamps or extra GPU waits.
    void SetPass(u64 key) noexcept { pass_key = key; }
    void ObserveDraw(u64 vs, u64 ps, u64 config, u32 pipeline_reject, u32 draw_reject,
                     u32 wave_reject, u64 resources, u64 input_elements, u32 instances,
                     u32 indirect_max, u64 pipeline_id, u64 vs_spv, u64 ps_spv);
    void CloseShaderGroup();
    // CPU durations are sampled on the same producer/slice as GPU timestamps.
    // Phases: mutex, bounded wait, render preparation, recorder, copies,
    // command end/setup, queue submit, command allocation/deferred operations.
    using SubmitPhases = std::array<u64, 8>;
    void ObserveSubmission(const SubmitPhases& ns);
    /// The label of the open segment, for Resume after a nested segment (transfers).
    [[nodiscard]] u64 Current() const noexcept {
        return current;
    }
    /// Continues the segment of `key` (a label seen before) where a nested one ends.
    void Resume(u64 key) {
        if (Capturing()) WriteTimestamp(key);
    }

    /// Whether `other` is the scheduler it records into (the presenter has its own).
    [[nodiscard]] bool Records(const Scheduler* other) const noexcept {
        return other == &scheduler;
    }

    /// At the display pass: closes the frame's last segment, reads an old frame's results.
    void BeginFrame();

private:
    GpuProfiler(const Instance& instance, Scheduler& scheduler, bool sampled_, u32 valid_bits);
    void WriteTimestamp(u64 key);
    void Collect(u32 slice);
    void Print();

    static constexpr u32 NumSlices = 4;
    static constexpr u32 SliceQueries = 4096;
    static inline GpuProfiler* instance_ptr = nullptr;

    vk::Device device;
    Scheduler& scheduler;
    vk::UniqueQueryPool pool;
    double period_ns = 1.0;
    u64 timestamp_mask = ~0ull;
    bool sampled = false, sample_active = false;
    u64 sample_frame = 0;
    u32 slice = 0;
    std::array<std::vector<u64>, NumSlices> keys; ///< label of each timestamp but the last
    std::array<u32, NumSlices> used{};
    std::array<bool, NumSlices> pending{};
    std::array<u64, NumSlices> ticks{}; ///< scheduler tick of each pending slice's last timestamp
    bool paused = false; ///< the next slice is still in flight: no timestamps this frame
    std::unordered_map<u64, std::string> described;
    struct Total {
        double ms = 0;
        u64 segments = 0;
    };
    std::unordered_map<u64, Total> totals;
    using DrawKey = std::array<u64, 10>;
    static constexpr u32 GroupBudget=48;
    static constexpr u32 GroupQueries=GroupBudget*2;
    struct ShaderGroup {
        DrawKey key{};
        u32 first_query=0;
        u64 draws=0, elements=0;
    };
    struct GroupTotal {
        double ms=0, max_ms=0;
        u64 intervals=0, draws=0, elements=0;
    };
    void ObserveShaderGroup(const DrawKey& key, u64 elements);
    void WriteGroupTimestamp(u32 query);
    void CollectShaderGroups(u32 which);
    vk::UniqueQueryPool group_pool;
    bool group_active=false, group_key_valid=false, group_open=false;
    DrawKey group_key{};
    u32 group_seen=0, group_offset=0, group_next_offset=0;
    std::array<std::vector<ShaderGroup>,NumSlices> shader_groups;
    std::array<u32,NumSlices> group_seen_counts{};
    std::array<bool,NumSlices> group_sample{};
    std::map<DrawKey,GroupTotal> group_totals;
    u64 group_frames=0, group_total_seen=0, group_total_measured=0, group_failed=0;
    u64 group_total_draws=0;
    struct DrawWork {
        u64 draws = 0, elements = 0, instances = 0, indirect_max = 0;
        void Add(const DrawWork& b) {
            draws += b.draws; elements += b.elements;
            instances += b.instances; indirect_max += b.indirect_max;
        }
    };
    std::array<std::map<DrawKey, DrawWork>, NumSlices> census;
    std::map<DrawKey, DrawWork> draw_totals;
    std::array<SubmitPhases, NumSlices> submit_ns{};
    std::array<u64, NumSlices> submit_count{};
    SubmitPhases submit_total_ns{};
    u64 submit_total_count = 0;
    u64 frames = 0;
    u64 current = 0, pass_key = 0;
    u64 skipped_samples = 0, failed_samples = 0, saturated_marks = 0;
    std::chrono::steady_clock::time_point window = std::chrono::steady_clock::now();
};

} // namespace Vulkan
