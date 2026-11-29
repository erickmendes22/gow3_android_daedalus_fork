// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <span>

#include <boost/container/small_vector.hpp>
#include <boost/container/static_vector.hpp>

#include "shader_recompiler/resource.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_pipeline_common.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

Pipeline::Pipeline(const Instance& instance_, Scheduler& scheduler_, DescriptorHeap& desc_heap_,
                   const Shader::Profile& profile_, vk::PipelineCache pipeline_cache,
                   bool is_compute_ /*= false*/)
    : instance{instance_}, scheduler{scheduler_}, desc_heap{desc_heap_}, profile{profile_},
      is_compute{is_compute_} {}

Pipeline::~Pipeline() = default;


void Pipeline::BindResources(DescriptorWrites& set_writes,
                             const Shader::PushData& push_data) const {
    const auto bind_point =
        IsCompute() ? vk::PipelineBindPoint::eCompute : vk::PipelineBindPoint::eGraphics;
    const auto stage_flags = IsCompute() ? vk::ShaderStageFlagBits::eCompute : AllGraphicsStageBits;
    const vk::PipelineLayout layout = *pipeline_layout;

    // The push-descriptor path has two consecutive Vulkan commands:
    // pushConstants followed by pushDescriptorSetKHR. Record them as one
    // ordered command instead of two RecordChunk virtual commands per draw.
    // This retains every descriptor update and every constant write; only
    // the host-side command/queue allocation is removed.
    if (uses_push_descriptors && (!set_writes.empty() ||
        (!IsCompute() && (scheduler.GraphicsResourceCacheEnabled() || scheduler.NativeDrawBatchEnabled())))) {
        const bool cached_graphics =
            !IsCompute() && (scheduler.GraphicsResourceCacheEnabled() || scheduler.NativeDrawBatchEnabled());
        if (!scheduler.IsRecordingDeferred()) {
            // The nondeferred Record() executes immediately; set_writes remains valid.
            if (cached_graphics) {
                scheduler.RecordBatchState([&](vk::CommandBuffer cmdbuf) {
                    scheduler.BindGraphicsResourcesCached(cmdbuf, layout, stage_flags, set_writes,
                                                         &push_data, sizeof(push_data));
                });
            } else {
                scheduler.Record([&](vk::CommandBuffer cmdbuf) {
                    cmdbuf.pushConstants(layout, stage_flags, 0u, sizeof(push_data), &push_data);
                    cmdbuf.pushDescriptorSetKHR(bind_point, layout, 0, set_writes);
                });
            }
            return;
        }
        // Keep the writes and their arrays in one allocation in the same
        // recorder chunk as the command. Copy only the payloads each write uses.
        constexpr size_t alignment = std::max({alignof(vk::WriteDescriptorSet),
            alignof(vk::DescriptorBufferInfo), alignof(vk::DescriptorImageInfo),
            alignof(vk::BufferView), alignof(Shader::PushData)});
        const auto align_up = [](size_t offset) {
            return (offset + alignment - 1) & ~(alignment - 1);
        };
        const size_t writes_bytes = set_writes.size() * sizeof(vk::WriteDescriptorSet);
        size_t bytes = writes_bytes;
        const auto size_payload = [&](const auto* pointer, size_t count) {
            if (pointer && count) bytes = align_up(bytes) + count * sizeof(*pointer);
        };
        for (const auto& write : set_writes) {
            size_payload(write.pBufferInfo, write.descriptorCount);
            size_payload(write.pImageInfo, write.descriptorCount);
            size_payload(write.pTexelBufferView, write.descriptorCount);
        }
        const size_t push_offset = align_up(bytes);
        bytes = push_offset + sizeof(push_data);
        const auto fill = [&](std::byte* data) {
            std::memcpy(data + push_offset, &push_data, sizeof(push_data));
            if (set_writes.empty()) return;
            std::memcpy(data, set_writes.data(), writes_bytes);
            auto* commands = reinterpret_cast<vk::WriteDescriptorSet*>(data);
            size_t offset = writes_bytes;
            const auto copy_payload = [&]<typename T>(const T*& pointer, size_t count) {
                if (!pointer || !count) return;
                offset = align_up(offset);
                const size_t size = count * sizeof(T);
                std::memcpy(data + offset, pointer, size);
                pointer = reinterpret_cast<const T*>(data + offset);
                offset += size;
            };
            for (auto& write : std::span{commands, set_writes.size()}) {
                copy_payload(write.pBufferInfo, write.descriptorCount);
                copy_payload(write.pImageInfo, write.descriptorCount);
                copy_payload(write.pTexelBufferView, write.descriptorCount);
            }
        };
        scheduler.RecordWithOwnedData(bytes, alignment, cached_graphics, fill,
            [recorder = &scheduler, bind_point, layout, stage_flags, push_offset,
             cached_graphics, count = set_writes.size()](vk::CommandBuffer cmdbuf, const std::byte* data) {
                const std::span writes{reinterpret_cast<const vk::WriteDescriptorSet*>(data), count};
                const void* constants = data + push_offset;
                if (cached_graphics) {
                    recorder->BindGraphicsResourcesCached(cmdbuf, layout, stage_flags, writes,
                                                          constants, sizeof(Shader::PushData));
                } else {
                    cmdbuf.pushConstants(layout, stage_flags, 0u, sizeof(Shader::PushData), constants);
                    cmdbuf.pushDescriptorSetKHR(bind_point, layout, 0, writes);
                }
            });
        return;
    }

    scheduler.Record([layout, stage_flags, push_data](vk::CommandBuffer cmdbuf) {
        cmdbuf.pushConstants(layout, stage_flags, 0u, sizeof(push_data), &push_data);
    });

    if (set_writes.empty()) {
        return;
    }
    // The non-push path must update descriptors on the calling thread before
    // binding the new set; no allocation/host update is moved to the recorder.
    const auto desc_set = desc_heap.Commit(*desc_layout);
    for (auto& set_write : set_writes) {
        set_write.dstSet = desc_set;
    }
    instance.GetDevice().updateDescriptorSets(set_writes, {});
    scheduler.Record([bind_point, layout, desc_set](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindDescriptorSets(bind_point, layout, 0, desc_set, {});
    });
}

std::string Pipeline::GetDebugString() const {
    std::string stage_desc;
    for (const auto& stage : stages) {
        if (stage) {
            const auto shader_name = PipelineCache::GetShaderName(stage->hw_stage, stage->pgm_hash);
            if (stage_desc.empty()) {
                stage_desc = shader_name;
            } else {
                stage_desc = fmt::format("{},{}", stage_desc, shader_name);
            }
        }
    }
    return stage_desc;
}

} // namespace Vulkan
