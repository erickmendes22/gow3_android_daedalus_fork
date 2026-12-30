// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/gow140_trace.h"
#include <mutex>
#include <map>
#include <vector>

// One Vulkan device per renderer process. Host passes have one set, at index 0.
// The scheduler commits a command buffer only after its previous tick retired.
// Never recycle sets on frame count, submission, or completion of a different queue.
namespace Vulkan::Sets149 {
struct Arena {
    std::vector<vk::DescriptorPool> pools;
    size_t index{};
};
inline std::mutex guard;
inline vk::Device device;
inline bool native = true;
inline std::map<VkPipelineLayout,vk::DescriptorSetLayout> layouts;
inline std::map<VkCommandBuffer,Arena> arenas;

inline vk::DescriptorSetLayoutCreateFlags Flags() {
    return native ? vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR :
                    vk::DescriptorSetLayoutCreateFlagBits{};
}
inline auto Layout(vk::Device dev, const vk::PipelineLayoutCreateInfo& ci) {
    auto result = dev.createPipelineLayoutUnique(ci);
    if (!native && result.result == vk::Result::eSuccess) {
        std::scoped_lock lock(guard);
        layouts[static_cast<VkPipelineLayout>(*result.value)] = ci.pSetLayouts[0];
    }
    return result;
}
inline void Recycle(vk::CommandBuffer cmd) {
    if (native) return;
    std::scoped_lock lock(guard);
    auto it = arenas.find(static_cast<VkCommandBuffer>(cmd));
    if (it == arenas.end()) return;
    auto& a = it->second;
    for (size_t i = 0; i <= a.index && i < a.pools.size(); ++i) {
        auto r = device.resetDescriptorPool(a.pools[i]);
        if (r != vk::Result::eSuccess) Gow140::Stop("reset sets",int(r),0,0);
    }
    a.index = 0;
}
inline void Clear() {
    std::scoped_lock lock(guard);
    for (auto& [_,a] : arenas)
        for (auto p : a.pools) device.destroyDescriptorPool(p);
    arenas.clear();
    layouts.clear();
    device = nullptr;
    native = true;
}
inline void Write(vk::CommandBuffer cmd, vk::PipelineBindPoint point,
                  vk::PipelineLayout layout, uint32_t first,
                  vk::ArrayProxy<const vk::WriteDescriptorSet> writes) {
    if (native) {
        cmd.pushDescriptorSetKHR(point,layout,first,writes);
        return;
    }
    std::scoped_lock lock(guard);
    auto it = layouts.find(static_cast<VkPipelineLayout>(layout));
    if (first || it == layouts.end()) Gow140::Stop("unknown host layout",-1,0,0);
    auto& a = arenas[static_cast<VkCommandBuffer>(cmd)];
    vk::DescriptorSet set;
    for (;;) {
        const bool fresh = a.index == a.pools.size();
        if (fresh) {
            using T = vk::DescriptorType;
            const vk::DescriptorPoolSize sizes[] = {
                {T::eUniformBuffer,128}, {T::eStorageBuffer,384},
                {T::eSampler,128}, {T::eSampledImage,256},
                {T::eCombinedImageSampler,256}, {T::eStorageImage,384}};
            auto pool = device.createDescriptorPool({.maxSets=128,.poolSizeCount=6,
                                                      .pPoolSizes=sizes});
            if (pool.result != vk::Result::eSuccess)
                Gow140::Stop("create host pool",int(pool.result),0,0);
            a.pools.push_back(pool.value);
        }
        const vk::DescriptorSetAllocateInfo ai{.descriptorPool=a.pools[a.index],
            .descriptorSetCount=1,.pSetLayouts=&it->second};
        auto r = device.allocateDescriptorSets(&ai,&set);
        if (r == vk::Result::eSuccess) break;
        if (fresh || (r != vk::Result::eErrorOutOfPoolMemory &&
                      r != vk::Result::eErrorFragmentedPool))
            Gow140::Stop("allocate host set",int(r),0,0);
        ++a.index;
    }
    std::vector<vk::WriteDescriptorSet> local(writes.begin(),writes.end());
    for (auto& w : local) w.dstSet = set;
    device.updateDescriptorSets(local,{});
    cmd.bindDescriptorSets(point,layout,first,1,&set,0,nullptr);
}
} // namespace Vulkan::Sets149
