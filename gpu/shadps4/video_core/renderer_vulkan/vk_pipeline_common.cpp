// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <span>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstdio>
#include "gow3_toggles.h"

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

void Pipeline::BuildUb2PushTemplate(std::span<const vk::DescriptorSetLayoutBinding> bindings) {
#ifdef __ANDROID__
    static const bool enabled = [] {
        const char* opt = std::getenv("GOW3_UB2_PUSH_TEMPLATE");
        return std::getenv("BB_AOT") && !(opt && opt[0] == '0');
    }();
    const auto& dispatch = VULKAN_HPP_DEFAULT_DISPATCHER;
    const char* low = std::getenv("GOW3_ANDROID_8GB_MEMORY");
    const bool turnip = instance.GetDriverID() == vk::DriverId::eMesaTurnip;
    const bool sparse_enabled = instance.SupportsSparseBuffers() &&
        !(low && low[0] == '1') && !std::getenv("GOW3_ARENA_PAGE_MB") &&
        (instance.GetDriverID() == vk::DriverId::eQualcommProprietary ||
         (turnip && scheduler.Ub2BindingMemoEnabled()));
    // Dense A6xx uses one full template per graphics layout, not the
    // combinatorial partial-template cache. All Vulkan capability checks remain.
    const bool dense_enabled = !instance.SupportsSparseBuffers() && turnip &&
        !IsCompute() && scheduler.Ub2BindingMemoEnabled();
    if (!enabled || !(sparse_enabled || dense_enabled) ||
        !uses_push_descriptors || bindings.empty() ||
        bindings.size() > Ub2DescriptorPayload::MaxBindings ||
        instance.ApiVersion() < VK_API_VERSION_1_1 ||
        !dispatch.vkCreateDescriptorUpdateTemplate ||
        !dispatch.vkDestroyDescriptorUpdateTemplate ||
        !dispatch.vkCmdPushDescriptorSetWithTemplateKHR) return;
    std::array<vk::DescriptorUpdateTemplateEntry, Ub2DescriptorPayload::MaxBindings> entries;
    for (u32 i = 0; i < bindings.size(); ++i) {
        const auto& b = bindings[i];
        if (b.binding != i || b.descriptorCount != 1 || b.pImmutableSamplers) return;
        switch (b.descriptorType) {
        case vk::DescriptorType::eUniformBuffer:
        case vk::DescriptorType::eStorageBuffer:
        case vk::DescriptorType::eSampledImage:
        case vk::DescriptorType::eStorageImage:
        case vk::DescriptorType::eSampler:
            break;
        default:
            return;
        }
        entries[i] = {
            .dstBinding = i,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = b.descriptorType,
            .offset = i * sizeof(Ub2DescriptorPayload::Slot),
            .stride = sizeof(Ub2DescriptorPayload::Slot),
        };
    }
    const vk::DescriptorUpdateTemplateCreateInfo ci{
        .descriptorUpdateEntryCount = static_cast<u32>(bindings.size()),
        .pDescriptorUpdateEntries = entries.data(),
        .templateType = vk::DescriptorUpdateTemplateType::ePushDescriptorsKHR,
        .descriptorSetLayout = *desc_layout,
        .pipelineBindPoint = IsCompute() ? vk::PipelineBindPoint::eCompute :
                                          vk::PipelineBindPoint::eGraphics,
        .pipelineLayout = *pipeline_layout,
        .set = 0,
    };
    auto [result, update] = instance.GetDevice().createDescriptorUpdateTemplateUnique(ci);
    if (result != vk::Result::eSuccess || !update) return;
    ub2_template_types.reserve(bindings.size());
    for (const auto& b : bindings) ub2_template_types.push_back(b.descriptorType);
    ub2_push_template = std::move(update);
#else
    (void)bindings;
#endif
}

vk::DescriptorUpdateTemplate Pipeline::FindUb2PartialTemplate(u64 mask) const {
    Ub2PartialTemplate* empty=nullptr;
    for (auto& entry:ub2_partial_templates) {
        if (entry.mask==mask) return entry.update ? *entry.update : vk::DescriptorUpdateTemplate{};
        if (!entry.mask && !empty) empty=&entry;
    }
    if (!empty) return {};
    if (ub2_partial_candidate!=mask) {
        ub2_partial_candidate=mask;
        ub2_partial_visits=1;
        return {};
    }
    if (++ub2_partial_visits<3) return {};
    std::array<vk::DescriptorUpdateTemplateEntry,Ub2DescriptorPayload::MaxBindings> entries;
    u32 count=0;
    for (u64 bits=mask;bits;bits&=bits-1) {
        const auto binding=static_cast<u32>(std::countr_zero(bits));
        entries[count]={
            .dstBinding=binding,
            .dstArrayElement=0,
            .descriptorCount=1,
            .descriptorType=ub2_template_types[binding],
            .offset=count*sizeof(Ub2DescriptorPayload::Slot),
            .stride=sizeof(Ub2DescriptorPayload::Slot),
        };
        ++count;
    }
    const vk::DescriptorUpdateTemplateCreateInfo ci{
        .descriptorUpdateEntryCount=count,
        .pDescriptorUpdateEntries=entries.data(),
        .templateType=vk::DescriptorUpdateTemplateType::ePushDescriptorsKHR,
        .descriptorSetLayout=*desc_layout,
        .pipelineBindPoint=vk::PipelineBindPoint::eGraphics,
        .pipelineLayout=*pipeline_layout,
        .set=0,
    };
    auto [result, update]=instance.GetDevice().createDescriptorUpdateTemplateUnique(ci);
    // Cache rejection too; do not retry a failed driver call every draw.
    empty->mask=mask;
    if (result==vk::Result::eSuccess && update) {
        empty->update=std::move(update);
        return *empty->update;
    }
    return {};
}

bool Pipeline::TryBindUb2PushTemplate(const DescriptorWrites& writes, const Shader::PushData& push_data,
                                     vk::ShaderStageFlags stage_flags) const {
    if (!ub2_push_template || !scheduler.IsRecordingDeferred() ||
        writes.size() != ub2_template_types.size()) return false;
    static const bool direct_payload = [] {
        const char* env = std::getenv("GOW3_UB2_DIRECT_PAYLOAD");
        return !(env && env[0] == '0');
    }();
    static_assert(sizeof(vk::DescriptorImageInfo) == sizeof(Ub2DescriptorPayload::Slot));
    static_assert(sizeof(vk::DescriptorBufferInfo) == sizeof(Ub2DescriptorPayload::Slot));
    std::array<const void*, Ub2DescriptorPayload::MaxBindings> sources;
    for (u32 i = 0; i < writes.size(); ++i) {
        const auto& w = writes[i];
        if (!Ub2DescriptorPayload::Matches(i, static_cast<u32>(ub2_template_types[i]),
                w.dstBinding, static_cast<u32>(w.descriptorType), w.descriptorCount,
                w.dstArrayElement, w.pNext != nullptr)) return false;
        const void* source = nullptr;
        switch (w.descriptorType) {
        case vk::DescriptorType::eUniformBuffer:
        case vk::DescriptorType::eStorageBuffer:
            source = w.pBufferInfo;
            break;
        case vk::DescriptorType::eSampledImage:
        case vk::DescriptorType::eStorageImage:
        case vk::DescriptorType::eSampler:
            source = w.pImageInfo;
            break;
        default:
            return false;
        }
        if (!source) return false;
        sources[i] = source;
    }
    const auto layout = *pipeline_layout;
    auto update = *ub2_push_template;
    u64 partial_mask=0;
    size_t payload_count=writes.size();
    static const bool partial_enabled=[] {
        const char* opt=std::getenv("GOW3_UB2_PARTIAL_PUSH");
        return !(opt&&opt[0]=='0');
    }();
    static const bool memo_enabled = [] {
        const char* env=std::getenv("GOW3_UB2_RESOURCE_MEMO");
        return !(env && env[0]=='0');
    }();
    const bool memo = memo_enabled && !IsCompute() && scheduler.Ub2BindingMemoEnabled();
    bool write_constants=true;
    if (memo) {
        auto& cache=scheduler.ResourceMemo();
        const auto changes=cache.Update(layout,
            std::span<const void* const>{sources.data(),writes.size()},
            std::as_bytes(std::span{&push_data,1u}));
        write_constants=changes.constants;
        if (Gow3Stats::enabled && !write_constants)
            Gow3Stats::ub2_push_constants_avoided.fetch_add(1,std::memory_order_relaxed);
        if (!changes.descriptors) {
            if (write_constants)
                scheduler.RecordPreservingGraphicsBindings([layout,stage_flags,push_data](vk::CommandBuffer cmd) {
                    cmd.pushConstants(layout,stage_flags,0u,sizeof(push_data),&push_data);
                });
            if (Gow3Stats::enabled) {
                Gow3Stats::ub2_descriptor_pushes_avoided.fetch_add(1,std::memory_order_relaxed);
                Gow3Stats::ub2_descriptors_avoided.fetch_add(writes.size(),std::memory_order_relaxed);
            }
            return true;
        }
        // Use a compact partial template only when at least two bindings
        // remain unchanged. Same-layout identity was checked by the memo.
        const auto changed=static_cast<size_t>(std::popcount(changes.dirty_mask));
        if (partial_enabled && instance.SupportsSparseBuffers() && changed && changed+2<=writes.size()) {
            if (auto candidate=FindUb2PartialTemplate(changes.dirty_mask)) {
                update=candidate;
                partial_mask=changes.dirty_mask;
                payload_count=changed;
                if (Gow3Stats::enabled) {
                    Gow3Stats::ub2_partial_pushes.fetch_add(1,std::memory_order_relaxed);
                    Gow3Stats::ub2_partial_slots_avoided.fetch_add(writes.size()-changed,std::memory_order_relaxed);
                }
            }
        }
    } else {
        scheduler.InvalidateResourceMemo();
    }
    const auto fill = [&](std::span<Ub2DescriptorPayload::Slot> dst) {
        if (memo) {
            const auto slots=scheduler.ResourceMemo().Slots();
            if (partial_mask) {
                size_t j=0;
                for (u64 bits=partial_mask;bits;bits&=bits-1)
                    dst[j++]=slots[std::countr_zero(bits)];
            } else {
                std::memcpy(dst.data(),slots.data(),dst.size_bytes());
            }
            return;
        }
        for (size_t i = 0; i < dst.size(); ++i)
            std::memcpy(dst[i].data, sources[i], sizeof(dst[i]));
    };
    const auto descriptors_only = [layout,update](vk::CommandBuffer cmd,
                std::span<const Ub2DescriptorPayload::Slot> data) {
        VULKAN_HPP_DEFAULT_DISPATCHER.vkCmdPushDescriptorSetWithTemplateKHR(
            static_cast<VkCommandBuffer>(cmd), static_cast<VkDescriptorUpdateTemplate>(update),
            static_cast<VkPipelineLayout>(layout), 0, data.data());
    };
    const auto submit_payload = [&](const auto& record) {
        if (direct_payload && scheduler.Ub2BindingMemoEnabled()) {
            scheduler.RecordGeneratedCompactPayload(payload_count, fill, record);
        } else {
            std::array<Ub2DescriptorPayload::Slot, Ub2DescriptorPayload::MaxBindings> packed;
            fill(std::span<Ub2DescriptorPayload::Slot>{packed.data(), payload_count});
            scheduler.RecordBindingPayload(
                std::span<const Ub2DescriptorPayload::Slot>{packed.data(), payload_count}, record);
        }
    };
    // Keep the old path available for A/B without altering the device clocks.
    static const bool compact_recorder=[] {
        const char* opt=std::getenv("GOW3_UB2_COMPACT_RECORDER");
        return !opt || opt[0]!='0';
    }();
    if(write_constants || !compact_recorder) {
        // Capture by value: recorder can execute after BindResources returns.
        // If constants must change, preserve the original command order.
        const auto with_constants=[layout,stage_flags,push_data,write_constants,descriptors_only](vk::CommandBuffer cmd,
                std::span<const Ub2DescriptorPayload::Slot> data) {
            if(write_constants)
                cmd.pushConstants(layout,stage_flags,0u,sizeof(push_data),&push_data);
            descriptors_only(cmd,data);
        };
        submit_payload(with_constants);
    } else {
        // Constants are already identical in this command-buffer epoch.
        // No PushData copy into the deferred descriptor-only closure.
        submit_payload(descriptors_only);
    }
    if (Gow3Stats::enabled) {
        Gow3Stats::ub2_template_pushes.fetch_add(1, std::memory_order_relaxed);
        Gow3Stats::ub2_template_descriptors.fetch_add(payload_count, std::memory_order_relaxed);
        Gow3Stats::ub2_template_metadata_avoided.fetch_add(
            payload_count * sizeof(vk::WriteDescriptorSet), std::memory_order_relaxed);
    }
    return true;
}

void Pipeline::BindResources(DescriptorWrites& set_writes,
                             const Shader::PushData& push_data) const {
    const auto bind_point =
        IsCompute() ? vk::PipelineBindPoint::eCompute : vk::PipelineBindPoint::eGraphics;
    const auto stage_flags = IsCompute() ? vk::ShaderStageFlagBits::eCompute : AllGraphicsStageBits;
    const vk::PipelineLayout layout = *pipeline_layout;
    if (TryBindUb2PushTemplate(set_writes, push_data, stage_flags)) return;
    // Any fallback update or bind may disturb the cached push set/layout.
    scheduler.InvalidateResourceMemo();
    scheduler.RecordPreservingGraphicsBindings([layout, stage_flags, push_data](vk::CommandBuffer cmdbuf) {
        cmdbuf.pushConstants(layout, stage_flags, 0u, sizeof(push_data), &push_data);
    });

    // Bind descriptor set.
    if (set_writes.empty()) {
        return;
    }

    if (uses_push_descriptors) {
        if (!scheduler.IsRecordingDeferred()) {
            scheduler.RecordPreservingGraphicsBindings([&](vk::CommandBuffer cmdbuf) {
                cmdbuf.pushDescriptorSetKHR(bind_point, layout, 0, set_writes);
            });
            return;
        }
        // Writes and the infos they point to are laid out in the recording chunk, with the
        // pointers already aimed at those copies: the command only carries a span.
        size_t bytes = set_writes.size() * sizeof(vk::WriteDescriptorSet) + 64;
        for (const auto& write : set_writes) {
            bytes += write.descriptorCount *
                         (sizeof(vk::DescriptorBufferInfo) + sizeof(vk::DescriptorImageInfo) +
                          sizeof(vk::BufferView)) +
                     32;
        }
        scheduler.ReserveRecordData(bytes);
        const auto writes = scheduler.RecordData(std::span<const vk::WriteDescriptorSet>{set_writes});
        auto* patched = const_cast<vk::WriteDescriptorSet*>(writes.data());
        for (size_t i = 0; i < writes.size(); ++i) {
            auto& write = patched[i];
            if (write.pBufferInfo) {
                write.pBufferInfo = scheduler.RecordData(std::span{write.pBufferInfo, write.descriptorCount}).data();
            }
            if (write.pImageInfo) {
                write.pImageInfo = scheduler.RecordData(std::span{write.pImageInfo, write.descriptorCount}).data();
            }
            if (write.pTexelBufferView) {
                write.pTexelBufferView =
                    scheduler.RecordData(std::span{write.pTexelBufferView, write.descriptorCount}).data();
            }
        }
        scheduler.RecordPreservingGraphicsBindings([bind_point, layout, writes](vk::CommandBuffer cmdbuf) {
            cmdbuf.pushDescriptorSetKHR(bind_point, layout, 0, writes);
        });
        return;
    }

    // Descriptor set updates are device calls: they stay on this thread.
    const auto desc_set = desc_heap.Commit(*desc_layout);
    for (auto& set_write : set_writes) {
        set_write.dstSet = desc_set;
    }
    instance.GetDevice().updateDescriptorSets(set_writes, {});
    scheduler.RecordPreservingGraphicsBindings([bind_point, layout, desc_set](vk::CommandBuffer cmdbuf) {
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
