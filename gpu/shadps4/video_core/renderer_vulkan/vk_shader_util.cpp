// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>
#include <cstdio>
#include <set>
#include <tuple>
#include <mutex>
#include <unordered_map>
#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/ub2_qcom_gpu_policy.h"
#include "video_core/renderer_vulkan/ub2_shader_cost.h"

namespace Vulkan {
namespace {
// Only shader creation and pipeline creation touch this map, never draws.
// Reused handles are overwritten even for non-fragment modules.
std::mutex ub2_shader_mutex;
struct Ub2ShaderProperties {
    Ub2Vrs::FragmentClass fragment_class;
    bool color_exports_only;
    bool independent_wave;
    Ub2ShaderCost::Summary cost;
};
std::unordered_map<VkShaderModule, Ub2ShaderProperties> ub2_shader_classes;
// Deduplicate actual SPIR-V variants, not just the guest shader hash.
std::set<std::tuple<u64,u64,u32>> ub2_shader_reported;
}
Ub2Vrs::FragmentClass GetUb2VrsFragmentClass(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it = ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it == ub2_shader_classes.end() ? Ub2Vrs::FragmentClass::Unknown : it->second.fragment_class;
}
bool IsUb2ColorExportsOnly(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it = ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it != ub2_shader_classes.end() && it->second.color_exports_only;
}

bool IsUb2IndependentGraphicsWave(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it!=ub2_shader_classes.end() && it->second.independent_wave;
}

void ReportUb2ShaderCost(vk::ShaderModule module, u64 guest_hash, u32 stage) {
    if (!module) return;
    Ub2ShaderProperties properties{};
    {
        std::scoped_lock lock{ub2_shader_mutex};
        const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
        if (it==ub2_shader_classes.end() || !it->second.cost.valid) return;
        properties=it->second;
        if (!ub2_shader_reported.emplace(guest_hash,properties.cost.digest,stage).second) return;
    }
    const auto& c=properties.cost;
    std::printf("UB2_SHADER_COST guest=%016llx spirv=%016llx stage=%u words=%u instructions=%u loads=%u stores=%u access_chains=%u image_ops=%u sampling=%u arithmetic=%u ext_inst=%u branches=%u loops=%u calls=%u derivatives=%u atomics=%u kills=%u subgroup=%u early_tests=%u depth_replace=%u pure_color=%u fragment_class=%u\n",
        static_cast<unsigned long long>(guest_hash),static_cast<unsigned long long>(c.digest),stage,
        c.words,c.instructions,c.loads,c.stores,c.access_chains,c.image_ops,c.sampling,c.arithmetic,
        c.ext_inst,c.branches,c.loops,c.calls,c.derivatives,c.atomics,c.kills,c.subgroup,
        c.early_tests,c.depth_replace,unsigned(properties.color_exports_only),unsigned(properties.fragment_class));
}

vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device) {
    const vk::ShaderModuleCreateInfo shader_info = {
        .codeSize = code.size() * sizeof(u32),
        .pCode = code.data(),
    };

    auto [module_result, module] = device.createShaderModule(shader_info);
    ASSERT_MSG(module_result == vk::Result::eSuccess, "Failed to compile SPIR-V shader: {}",
               vk::to_string(module_result));
#ifdef __ANDROID__
    static const bool classify = std::getenv("BB_AOT") != nullptr;
    if (classify && module) {
        const auto type = Ub2Vrs::Classify(code);
        const bool color_exports_only = (type == Ub2Vrs::FragmentClass::Color ||
            type == Ub2Vrs::FragmentClass::Position) && Ub2QcomGpu::ColorExportsOnly(code);
        const bool independent_wave=color_exports_only ||
            (type==Ub2Vrs::FragmentClass::Unknown && Ub2QcomGpu::IndependentGraphicsWave(code));
        const auto cost=Ub2ShaderCost::Analyze(code);
        std::scoped_lock lock{ub2_shader_mutex};
        ub2_shader_classes.insert_or_assign(static_cast<VkShaderModule>(module),
            Ub2ShaderProperties{type, color_exports_only, independent_wave, cost});
    }
#endif
    return module;
}

} // namespace Vulkan
