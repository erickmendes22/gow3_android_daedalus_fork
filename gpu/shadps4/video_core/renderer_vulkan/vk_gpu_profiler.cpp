// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdlib>

#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

void GpuProfiler::Init(const Instance& instance, Scheduler& scheduler) {
    const char* env = std::getenv("GOW3_GPU_PROFILE");
    const bool detailed = env && env[0] == '1';
#ifdef __ANDROID__
    const bool sampled = !env && std::getenv("BB_AOT");
#else
    const bool sampled = false;
#endif
    if ((!detailed && !sampled) || instance_ptr || !instance.IsHostQueryResetSupported()) return;
    const auto families = instance.GetPhysicalDevice().getQueueFamilyProperties();
    const auto queue = instance.GetGraphicsQueueFamilyIndex();
    if (queue >= families.size() || !families[queue].timestampValidBits) {
        std::printf("UB2_GPU_PROFILE unavailable=no-timestamps\n");
        return;
    }
    auto* candidate = new GpuProfiler(instance, scheduler, sampled, families[queue].timestampValidBits);
    if (candidate->pool) instance_ptr = candidate;
    else delete candidate;
}

GpuProfiler::GpuProfiler(const Instance& instance, Scheduler& scheduler_, bool sampled_, u32 valid_bits)
    : device{instance.GetDevice()}, scheduler{scheduler_}, sampled{sampled_} {
    const char* detail_env=std::getenv("GOW3_UB2_COST_DETAIL");
    detail=detail_env && detail_env[0]=='1';
    if (valid_bits < 64) timestamp_mask = (u64{1} << valid_bits) - 1;
    const vk::QueryPoolCreateInfo info = {
        .queryType = vk::QueryType::eTimestamp,
        .queryCount = NumSlices * SliceQueries,
    };
    auto [result, created] = device.createQueryPoolUnique(info);
    if (result != vk::Result::eSuccess) {
        std::printf("UB2_GPU_PROFILE unavailable=query-pool\n");
        return;
    }
    pool = std::move(created);
    device.resetQueryPool(*pool, 0, NumSlices * SliceQueries);
    period_ns = instance.GetPhysicalDevice().getProperties().limits.timestampPeriod;
    for (auto& k : keys) {
        k.reserve(SliceQueries);
    }
    std::printf("GPU profile: %s (timestamp period %.2f ns)\n",
                sampled ? "sampled 1/64 frames" : "continuous", period_ns);
}

void GpuProfiler::ObserveDraw(u64 vs, u64 ps, u64 config, u32 pipeline_reject,
                              u32 draw_reject, u32 wave_reject, u64 resources,
                              u64 input_elements, u32 instances, u32 indirect_max) {
    if (!CensusEnabled() || paused) return;
    DrawKey key{pass_key, vs, ps, config,
                u64(pipeline_reject) | (u64(draw_reject) << 32), wave_reject, resources};
    auto& work = census[slice][key];
    ++work.draws;
    work.elements += input_elements;
    work.instances += instances;
    work.indirect_max += indirect_max;
}

void GpuProfiler::ObserveSubmission(const SubmitPhases& ns) {
    if (!Capturing() || paused) return;
    for (size_t i=0;i<ns.size();++i) submit_ns[slice][i]+=ns[i];
    ++submit_count[slice];
}

void GpuProfiler::WriteTimestamp(u64 key) {
    if (!Capturing() || paused) return;
    if (used[slice] + 1 >= SliceQueries) {
        ++saturated_marks;
        return;
    }
    // Outside render passes: radv_CmdWriteTimestamp2 crashed inside some. Marks sit where a
    // pass, dispatch or submission ends anyway.
    scheduler.EndRendering();
    const u32 query = slice * SliceQueries + used[slice]++;
    keys[slice].push_back(key);
    current = key;
    scheduler.RecordPreservingGraphicsBindings([pool = *pool, query](vk::CommandBuffer cmdbuf) {
        cmdbuf.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands, pool, query);
    });
}

void GpuProfiler::BeginFrame() {
    if (sampled) {
        // Only one frame in 64 gets detailed pass timestamps. No extra waits
        // for query results, and no per-pass timestamp work on other frames.
        ++sample_frame;
        if (sample_active) {
            if (used[slice] > 0 && used[slice] < SliceQueries) {
                scheduler.EndRendering();
                const u32 query = slice * SliceQueries + used[slice]++;
                scheduler.RecordPreservingGraphicsBindings([pool = *pool, query](vk::CommandBuffer cmdbuf) {
                    cmdbuf.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands, pool, query);
                });
                pending[slice] = true;
                ticks[slice] = scheduler.CurrentTick();
            }
            sample_active = false;
        }
        if ((sample_frame & 63u) != 0) return;
        const u32 next = (slice + 1) % NumSlices;
        if (pending[next] && !scheduler.IsFree(ticks[next])) {
            ++skipped_samples;
            Print();
            return;
        }
        slice = next;
        if (pending[slice]) Collect(slice);
        if (used[slice]) device.resetQueryPool(*pool, slice * SliceQueries, used[slice]);
        used[slice] = 0;
        keys[slice].clear();
        census[slice].clear();
        submit_ns[slice] = {};
        submit_count[slice] = 0;
        pending[slice] = false;
        pass_key = 0;
        sample_active = true;
        Print();
        Mark(0x5542324652414d45ull, [] {
            return std::string{"frame start / unclassified GPU work"};
        });
        return;
    }
    // Close the frame: one more timestamp without a label.
    if (!paused && used[slice] > 0 && used[slice] < SliceQueries) {
        scheduler.EndRendering();
        const u32 query = slice * SliceQueries + used[slice]++;
        scheduler.RecordPreservingGraphicsBindings([pool = *pool, query](vk::CommandBuffer cmdbuf) {
            cmdbuf.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands, pool, query);
        });
        pending[slice] = true;
        ticks[slice] = scheduler.CurrentTick();
    }
    // The oldest slice, four frames back. While the GPU has not finished it (or its command
    // buffer is not even submitted), its queries can be neither read nor reset: skip this
    // frame's timestamps instead of waiting, which deadlocked during video playback.
    const u32 next = (slice + 1) % NumSlices;
    paused = pending[next] && !scheduler.IsFree(ticks[next]);
    if (paused) {
        Print();
        return;
    }
    slice = next;
    if (pending[slice]) {
        Collect(slice);
    }
    if (used[slice]) {
        device.resetQueryPool(*pool, slice * SliceQueries, used[slice]);
    }
    used[slice] = 0;
    keys[slice].clear();
    census[slice].clear();
    submit_ns[slice] = {};
    submit_count[slice] = 0;
    pass_key = 0;
    pending[slice] = false;
    Print();
}

void GpuProfiler::Collect(u32 which) {
    const u32 count = used[which];
    std::vector<u64> stamps(count);
    // BeginFrame only collects a slice the GPU has finished, so the results are there.
    const auto result = device.getQueryPoolResults(
        *pool, which * SliceQueries, count, count * sizeof(u64), stamps.data(), sizeof(u64),
        vk::QueryResultFlagBits::e64);
    if (result != vk::Result::eSuccess || count < 2 || keys[which].size() < count - 1) {
        ++failed_samples;
        return;
    }
    for (const auto& [key, work] : census[which]) draw_totals[key].Add(work);
    for (size_t i=0;i<submit_total_ns.size();++i) submit_total_ns[i]+=submit_ns[which][i];
    submit_total_count+=submit_count[which];
    for (u32 i = 0; i + 1 < count; ++i) {
        const double ms = double((stamps[i + 1] - stamps[i]) & timestamp_mask) * period_ns / 1e6;
        auto& total = totals[keys[which][i]];
        total.ms += ms;
        ++total.segments;
    }
    ++frames;
}

void GpuProfiler::Print() {
    const auto now = std::chrono::steady_clock::now();
    if (now - window < std::chrono::seconds(5) || frames == 0) {
        return;
    }
    window = now;
    std::vector<std::pair<u64, Total>> sorted(totals.begin(), totals.end());
    std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
    double sum = 0;
    for (const auto& [key, total] : sorted) {
        sum += total.ms;
    }
    std::printf("GPU profile: %.2f ms/frame over %llu %sframes, %zu labels\n", sum / frames,
                static_cast<unsigned long long>(frames), sampled ? "sampled " : "", sorted.size());
    // One aggregate line and the 12 largest intervals; full census is opt-in.
    double color1=0,color2=0,depth1=0,depth2=0,gap=0,other=0;
    for (const auto& [key,total]:sorted) {
        const auto& label=described[key];
        if(label.starts_with("pass ")) {
            const auto left=label.find('['),right=label.find(']');
            const bool depth=left!=std::string::npos && right!=std::string::npos &&
                (right==left+1 || label.substr(left+1,right-left-1)=="- ");
            const bool msaa=label.find("vk_samples=2")!=std::string::npos;
            (depth ? (msaa?depth2:depth1) : (msaa?color2:color1))+=total.ms;
        } else if(label.find("queue gap")!=std::string::npos) gap+=total.ms;
        else other+=total.ms;
    }
    std::printf("UB2_COST_SUMMARY color1_ms=%.4f color2_ms=%.4f depth1_ms=%.4f depth2_ms=%.4f gap_ms=%.4f other_ms=%.4f skipped=%llu failed=%llu saturated=%llu\n",
        color1/frames,color2/frames,depth1/frames,depth2/frames,gap/frames,other/frames,
        static_cast<unsigned long long>(skipped_samples),static_cast<unsigned long long>(failed_samples),
        static_cast<unsigned long long>(saturated_marks));
    const auto count=detail?sorted.size():std::min<std::size_t>(sorted.size(),12);
    for (std::size_t i=0;i<count;++i) {
        const auto& [key,total]=sorted[i];
        std::printf("  %6.3f ms/frame %5.1f/frame  %s cost_id=%016llx\n",
                    total.ms / frames, double(total.segments) / frames,
                    described[key].c_str(), static_cast<unsigned long long>(key));
    }
    const auto per_frame = [&](size_t i) { return double(submit_total_ns[i]) / (1e6 * frames); };
    std::printf("UB2_COST_SUBMIT frames=%llu calls=%llu mutex_ms=%.4f throttle_ms=%.4f prepare_ms=%.4f recorder_ms=%.4f host_copy_ms=%.4f cmd_setup_ms=%.4f queue_submit_ms=%.4f recycle_ms=%.4f\n",
        static_cast<unsigned long long>(frames), static_cast<unsigned long long>(submit_total_count),
        per_frame(0),per_frame(1),per_frame(2),per_frame(3),per_frame(4),per_frame(5),per_frame(6),per_frame(7));
    if (sampled && detail) {
        std::vector<std::pair<DrawKey, DrawWork>> groups(draw_totals.begin(), draw_totals.end());
        const auto duration = [&](u64 pass) {
            const auto it=totals.find(pass);
            return it==totals.end() ? 0.0 : it->second.ms;
        };
        std::ranges::sort(groups, [&](const auto& a, const auto& b) {
            const double ta=duration(a.first[0]), tb=duration(b.first[0]);
            if (ta != tb) return ta > tb;
            return a.second.draws > b.second.draws;
        });
        std::map<u64, DrawWork> pass_totals;
        DrawWork all{}, omitted{};
        for (const auto& [key, work] : groups) {
            all.Add(work); pass_totals[key[0]].Add(work);
        }
        for (const auto& [pass, work] : pass_totals) {
            std::printf("UB2_COST_PASS id=%016llx ms_per_frame=%.4f draws=%llu input_elements=%llu instances=%llu indirect_max=%llu\n",
                        static_cast<unsigned long long>(pass), duration(pass)/frames,
                        static_cast<unsigned long long>(work.draws),
                        static_cast<unsigned long long>(work.elements),
                        static_cast<unsigned long long>(work.instances),
                        static_cast<unsigned long long>(work.indirect_max));
        }
        constexpr size_t max_groups=1024;
        const size_t reported=std::min(groups.size(),max_groups);
        for (size_t i=0;i<groups.size();++i) {
            const auto& [k,w]=groups[i];
            if (i>=reported) { omitted.Add(w); continue; }
            std::printf("UB2_COST_DRAW pass=%016llx vs=%016llx ps=%016llx config=%016llx vrs_pipeline=%08x vrs_draw=%08x wave_reject=%08x resources=%016llx draws=%llu input_elements=%llu instances=%llu indirect_max=%llu\n",
                static_cast<unsigned long long>(k[0]), static_cast<unsigned long long>(k[1]),
                static_cast<unsigned long long>(k[2]), static_cast<unsigned long long>(k[3]),
                static_cast<unsigned>(k[4]), static_cast<unsigned>(k[4]>>32),
                static_cast<unsigned>(k[5]), static_cast<unsigned long long>(k[6]),
                static_cast<unsigned long long>(w.draws), static_cast<unsigned long long>(w.elements),
                static_cast<unsigned long long>(w.instances), static_cast<unsigned long long>(w.indirect_max));
        }
        std::printf("UB2_COST_COVERAGE frames=%llu gpu_labels=%zu pass_groups=%zu shader_groups=%zu reported=%zu omitted_draws=%llu sampled_draws=%llu skipped_samples=%llu failed_samples=%llu saturated_marks=%llu\n",
            static_cast<unsigned long long>(frames), sorted.size(),pass_totals.size(),groups.size(),reported,
            static_cast<unsigned long long>(omitted.draws),static_cast<unsigned long long>(all.draws),
            static_cast<unsigned long long>(skipped_samples),static_cast<unsigned long long>(failed_samples),
            static_cast<unsigned long long>(saturated_marks));
    }
    totals.clear();
    draw_totals.clear();
    submit_total_ns = {};
    submit_total_count = 0;
    skipped_samples = failed_samples = saturated_marks = 0;
    frames = 0;
}

} // namespace Vulkan
