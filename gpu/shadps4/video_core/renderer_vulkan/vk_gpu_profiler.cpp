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
#ifdef __ANDROID__
    const char* fine=std::getenv("GOW3_UB2_SHADER_GROUP_TIMING");
    const bool qualified=sampled && scheduler.Ub2BindingMemoEnabled() &&
        instance.GetDriverID()==vk::DriverId::eQualcommProprietary &&
        instance.GetPhysicalDevice().getProperties().limits.timestampComputeAndGraphics &&
        (!fine || fine[0]!='0');
    if (qualified) {
        const vk::QueryPoolCreateInfo ci{
            .queryType=vk::QueryType::eTimestamp,
            .queryCount=NumSlices*GroupQueries,
        };
        auto [status, created_group_pool]=device.createQueryPoolUnique(ci);
        if(status==vk::Result::eSuccess && created_group_pool) {
            group_pool=std::move(created_group_pool);
            device.resetQueryPool(*group_pool,0,NumSlices*GroupQueries);
            for(auto& groups:shader_groups) groups.reserve(GroupBudget);
        }
    }
    std::printf("UB2_SHADER_GROUP_CAPS enabled=%u sample_interval=256 group_budget=%u qualified=%u\n",
        unsigned(bool(group_pool)),GroupBudget,unsigned(qualified));
#endif
}

void GpuProfiler::ObserveDraw(u64 vs, u64 ps, u64 config, u32 pipeline_reject,
                              u32 draw_reject, u32 wave_reject, u64 resources,
                              u64 input_elements, u32 instances, u32 indirect_max,
                              u64 pipeline_id, u64 vs_spv, u64 ps_spv) {
    if (!Capturing() || paused) return;
    DrawKey key{pass_key, vs, ps, config,
                u64(pipeline_reject) | (u64(draw_reject) << 32), wave_reject, resources,
                pipeline_id,vs_spv,ps_spv};
    if (group_active) ObserveShaderGroup(key,input_elements);
    auto& work = census[slice][key];
    ++work.draws;
    work.elements += input_elements;
    work.instances += instances;
    work.indirect_max += indirect_max;
}

void GpuProfiler::WriteGroupTimestamp(u32 query) {
    // Valid in non-multiview dynamic rendering; qualified Qualcomm only.
    // No render-pass split, query wait or explicit barrier.
    scheduler.RecordPreservingGraphicsBindings([pool=*group_pool,query](vk::CommandBuffer cmdbuf) {
        cmdbuf.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands,pool,query);
    });
}

void GpuProfiler::CloseShaderGroup() {
    if (!group_active) return;
    if(group_open) {
        WriteGroupTimestamp(shader_groups[slice].back().first_query+1);
        group_open=false;
    }
    group_key_valid=false;
}

void GpuProfiler::ObserveShaderGroup(const DrawKey& key,u64 elements) {
    if (!group_active) return;
    if (!group_key_valid || group_key!=key) {
        CloseShaderGroup();
        group_key=key;
        group_key_valid=true;
        const auto ordinal=group_seen++;
        if (ordinal>=group_offset && ordinal-group_offset<GroupBudget) {
            auto& groups=shader_groups[slice];
            if (groups.size()<GroupBudget) {
                const u32 query=slice*GroupQueries+u32(groups.size())*2;
                groups.push_back(ShaderGroup{key,query,0,0});
                WriteGroupTimestamp(query);
                group_open=true;
            }
        }
    }
    if(group_open) {
        ++shader_groups[slice].back().draws;
        shader_groups[slice].back().elements+=elements;
    }
}

void GpuProfiler::CollectShaderGroups(u32 which) {
    if(!group_sample[which]) return;
    ++group_frames;
    group_total_seen+=group_seen_counts[which];
    const auto& groups=shader_groups[which];
    if(groups.empty()) return;
    std::array<u64,GroupQueries> values{};
    const u32 count=u32(groups.size())*2;
    const auto status=device.getQueryPoolResults(*group_pool,which*GroupQueries,count,
        count*sizeof(u64),values.data(),sizeof(u64),vk::QueryResultFlagBits::e64);
    if(status!=vk::Result::eSuccess) {
        ++group_failed;
        return;
    }
    for(u32 i=0;i<groups.size();++i) {
        const auto& g=groups[i];
        const double ms=double((values[2*i+1]-values[2*i])&timestamp_mask)*period_ns/1e6;
        auto& dst=group_totals[g.key];
        dst.ms+=ms;
        dst.max_ms=std::max(dst.max_ms,ms);
        ++dst.intervals;
        dst.draws+=g.draws;
        dst.elements+=g.elements;
        ++group_total_measured;
        group_total_draws+=g.draws;
    }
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
            CloseShaderGroup();
            if (group_active) {
                group_seen_counts[slice]=group_seen;
                group_next_offset=group_seen>group_offset+GroupBudget ? group_offset+GroupBudget : 0;
            }
            group_active=false;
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
        if (pending[slice]) {
            CollectShaderGroups(slice);
            if (!group_sample[slice]) Collect(slice);
        }
        if (group_pool && !shader_groups[slice].empty()) {
            device.resetQueryPool(*group_pool,slice*GroupQueries,u32(shader_groups[slice].size())*2);
        }
        shader_groups[slice].clear();
        group_seen_counts[slice]=0;
        group_sample[slice]=group_pool && (sample_frame & 255u)==0;
        group_active=group_sample[slice];
        group_seen=0;
        group_key_valid=group_open=false;
        group_offset=group_next_offset;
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
    if (group_frames) {
        for(const auto& [k,g]:group_totals) {
            std::printf("UB2_SHADER_GROUP pass=%016llx vs=%016llx ps=%016llx config=%016llx pipeline=%016llx vs_spv=%016llx ps_spv=%016llx intervals=%llu draws=%llu elements=%llu total_ms=%.6f mean_ms=%.6f max_ms=%.6f\n",
                static_cast<unsigned long long>(k[0]),static_cast<unsigned long long>(k[1]),
                static_cast<unsigned long long>(k[2]),static_cast<unsigned long long>(k[3]),
                static_cast<unsigned long long>(k[7]),static_cast<unsigned long long>(k[8]),
                static_cast<unsigned long long>(k[9]),static_cast<unsigned long long>(g.intervals),
                static_cast<unsigned long long>(g.draws),static_cast<unsigned long long>(g.elements),
                g.ms,g.ms/double(g.intervals),g.max_ms);
        }
        std::printf("UB2_SHADER_GROUP_COVERAGE frames=%llu eligible_groups=%llu measured_groups=%llu draws=%llu failed_samples=%llu baseline_excluded=1\n",
            static_cast<unsigned long long>(group_frames),static_cast<unsigned long long>(group_total_seen),
            static_cast<unsigned long long>(group_total_measured),static_cast<unsigned long long>(group_total_draws),
            static_cast<unsigned long long>(group_failed));
        group_totals.clear();
        group_frames=group_total_seen=group_total_measured=group_total_draws=group_failed=0;
    }
    std::vector<std::pair<u64, Total>> sorted(totals.begin(), totals.end());
    std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
    double sum = 0;
    for (const auto& [key, total] : sorted) {
        sum += total.ms;
    }
    std::printf("GPU profile: %.2f ms/frame over %llu %sframes, %zu labels\n", sum / frames,
                static_cast<unsigned long long>(frames), sampled ? "sampled " : "", sorted.size());
    // Export every timing label, not only the top 30.
    for (const auto& [key, total] : sorted) {
        std::printf("  %6.3f ms/frame %5.1f/frame  %s cost_id=%016llx\n",
                    total.ms / frames, double(total.segments) / frames,
                    described[key].c_str(), static_cast<unsigned long long>(key));
    }
    const auto per_frame = [&](size_t i) { return double(submit_total_ns[i]) / (1e6 * frames); };
    std::printf("UB2_COST_SUBMIT frames=%llu calls=%llu mutex_ms=%.4f throttle_ms=%.4f prepare_ms=%.4f recorder_ms=%.4f host_copy_ms=%.4f cmd_setup_ms=%.4f queue_submit_ms=%.4f recycle_ms=%.4f\n",
        static_cast<unsigned long long>(frames), static_cast<unsigned long long>(submit_total_count),
        per_frame(0),per_frame(1),per_frame(2),per_frame(3),per_frame(4),per_frame(5),per_frame(6),per_frame(7));
    if (sampled) {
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
            std::printf("UB2_COST_DRAW pass=%016llx vs=%016llx ps=%016llx config=%016llx vrs_pipeline=%08x vrs_draw=%08x wave_reject=%08x resources=%016llx draws=%llu input_elements=%llu instances=%llu indirect_max=%llu pipeline=%016llx vs_spv=%016llx ps_spv=%016llx\n",
                static_cast<unsigned long long>(k[0]), static_cast<unsigned long long>(k[1]),
                static_cast<unsigned long long>(k[2]), static_cast<unsigned long long>(k[3]),
                static_cast<unsigned>(k[4]), static_cast<unsigned>(k[4]>>32),
                static_cast<unsigned>(k[5]), static_cast<unsigned long long>(k[6]),
                static_cast<unsigned long long>(w.draws), static_cast<unsigned long long>(w.elements),
                static_cast<unsigned long long>(w.instances), static_cast<unsigned long long>(w.indirect_max),
                static_cast<unsigned long long>(k[7]),static_cast<unsigned long long>(k[8]),
                static_cast<unsigned long long>(k[9]));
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
