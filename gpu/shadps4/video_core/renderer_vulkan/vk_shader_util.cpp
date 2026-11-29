// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>
#include <cstdio>
#include "video_core/renderer_vulkan/ub2_shader_policy.h"
#include <mutex>
#include <unordered_map>
#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {
namespace {
// Only shader creation and pipeline creation touch this map, never draws.
// Reused handles are overwritten even for non-fragment modules.
std::mutex ub2_shader_mutex;
std::unordered_map<VkShaderModule, Ub2Vrs::FragmentClass> ub2_shader_classes;
std::unordered_map<VkShaderModule,std::vector<u32>> ub2_early_sources;
VkDevice ub2_device{};
size_t ub2_early_bytes=0;
constexpr size_t EarlyBudget=8*1024*1024;
}
Ub2Vrs::FragmentClass GetUb2VrsFragmentClass(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it = ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it == ub2_shader_classes.end() ? Ub2Vrs::FragmentClass::Unknown : it->second;
}

void ConfigureUb2ShaderPolicy(vk::Device device, bool enabled) {
    std::scoped_lock lock{ub2_shader_mutex};
    ub2_device=enabled ? static_cast<VkDevice>(device) : VK_NULL_HANDLE;
    ub2_early_sources.clear();
    ub2_early_bytes=0;
}
vk::UniqueShaderModule CreateUb2EarlyModule(vk::Device device, vk::ShaderModule original) {
    std::vector<u32> words;
    {
        std::scoped_lock lock{ub2_shader_mutex};
        if (ub2_device!=static_cast<VkDevice>(device)) return {};
        auto it=ub2_early_sources.find(static_cast<VkShaderModule>(original));
        if (it==ub2_early_sources.end()) return {};
        words=it->second;
    }
    const vk::ShaderModuleCreateInfo info{.codeSize=words.size()*sizeof(u32),
                                          .pCode=words.data()};
    auto [result,module]=device.createShaderModuleUnique(info);
    if (result!=vk::Result::eSuccess) return {};
    return std::move(module);
}
vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device, u64 guest_hash) {
    bool optimize=false;
    {
        std::scoped_lock lock{ub2_shader_mutex};
        optimize=ub2_device && ub2_device==static_cast<VkDevice>(device) &&
                 Ub2Shader::HotShader(guest_hash);
    }
    Ub2Shader::Result optimized;
    std::vector<u32> early;
    auto actual=code;
    if (optimize) {
        optimized=Ub2Shader::Optimize(code);
        if (optimized.duplicates) actual=optimized.words;
        early=Ub2Shader::EarlyVariant(actual);
    }
    const vk::ShaderModuleCreateInfo shader_info = {
        .codeSize = actual.size() * sizeof(u32),
        .pCode = actual.data(),
    };

    auto [module_result, module] = device.createShaderModule(shader_info);
    if (module_result!=vk::Result::eSuccess && optimized.duplicates) {
        const vk::ShaderModuleCreateInfo original_info{.codeSize=code.size()*sizeof(u32),
                                                       .pCode=code.data()};
        auto original=device.createShaderModule(original_info);
        module_result=original.result;
        module=original.value;
        actual=code;
        optimized.duplicates=0;
        early.clear();
    }
    ASSERT_MSG(module_result == vk::Result::eSuccess, "Failed to compile SPIR-V shader: {}",
               vk::to_string(module_result));
#ifdef __ANDROID__
    static const bool classify = std::getenv("BB_AOT") != nullptr;
    if (classify && module) {
        const auto type = Ub2Vrs::Classify(actual);
        std::scoped_lock lock{ub2_shader_mutex};
        const auto key=static_cast<VkShaderModule>(module);
        ub2_shader_classes.insert_or_assign(key,type);
        if (auto it=ub2_early_sources.find(key); it!=ub2_early_sources.end()) {
            ub2_early_bytes-=it->second.size()*sizeof(u32);
            ub2_early_sources.erase(it);
        }
        const auto bytes=early.size()*sizeof(u32);
        const bool accepted=bytes && bytes<=EarlyBudget-ub2_early_bytes;
        if (accepted) {
            ub2_early_bytes+=bytes;
            ub2_early_sources.emplace(key,std::move(early));
        }
        if (optimize) std::printf("UB2_SHADER_OPT hash=%016llx cse=%u early_candidate=%d\n",
            static_cast<unsigned long long>(guest_hash),optimized.duplicates,int(accepted));
    }
#endif
    return module;
}

} // namespace Vulkan
