// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>
#include <cstdio>
#include <set>
#include <mutex>
#include <unordered_map>
#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/ub2_qcom_gpu_policy.h"
#include "video_core/renderer_vulkan/ub2_shader_exact.h"

namespace Vulkan {
namespace {
// Only shader creation and pipeline creation touch this map, never draws.
// Reused handles are overwritten even for non-fragment modules.
std::mutex ub2_shader_mutex;
struct Ub2ShaderProperties {
    Ub2Vrs::FragmentClass fragment_class;
    bool color_exports_only;
    bool independent_wave;
    bool exact_optimized;
    bool refined;
    std::shared_ptr<const Ub2Matrix::Candidate> matrix;
};
std::unordered_map<VkShaderModule, Ub2ShaderProperties> ub2_shader_classes;
#ifdef __ANDROID__
std::set<u64> ub2_exact_reported;
#endif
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

bool IsUb2ShaderExactOptimized(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it!=ub2_shader_classes.end() && it->second.exact_optimized;
}

bool IsUb2ShaderRefined(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it!=ub2_shader_classes.end() && it->second.refined;
}
std::shared_ptr<const Ub2Matrix::Candidate> GetUb2MatrixCandidate(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it==ub2_shader_classes.end()?nullptr:it->second.matrix;
}

vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device) {
    auto submitted=code;
#ifdef __ANDROID__
    static const bool exact_enabled=[] {
        const char* opt=std::getenv("GOW3_UB2_SHADER_EXACT");
        return std::getenv("BB_AOT") && (!opt || opt[0]!='0');
    }();
    Ub2ShaderExact::Result exact;
    bool refined=false;
    std::vector<u32> prior_words;
    unsigned prior_removed=0;
    static const bool refinement_enabled=[] {
        const char* opt=std::getenv("GOW3_UB2_SHADER_REFINED");
        return !opt || opt[0]!='0';
    }();
    if(exact_enabled) {
        exact=Ub2ShaderExact::Optimize(code);
        if(refinement_enabled) {
            const auto input=exact.words.empty()?code:std::span<const u32>{exact.words};
            auto color=Ub2Matrix::ColorExact(input);
            if(!color.words.empty()) {
                prior_words=std::move(exact.words);
                prior_removed=exact.removed;
                exact.words=std::move(color.words);
                exact.removed+=color.removed;
                refined=true;
            } else if(exact.words.empty()) {
                exact.words=Ub2Matrix::DepthResolve(code);
                if(!exact.words.empty()) {exact.removed=6;refined=true;}
            }
        }
    }
    bool changed=!exact.words.empty();
    if(changed) submitted=std::span<const u32>{exact.words};
#endif
    vk::ShaderModuleCreateInfo shader_info = {
        .codeSize = submitted.size() * sizeof(u32),
        .pCode = submitted.data(),
    };

    auto [module_result, module] = device.createShaderModule(shader_info);
#ifdef __ANDROID__
    if(changed && refined && !prior_words.empty() &&
       (module_result!=vk::Result::eSuccess || !module)) {
        if(module) device.destroyShaderModule(module);
        exact.words=std::move(prior_words);
        exact.removed=prior_removed;
        submitted=std::span<const u32>{exact.words};
        shader_info.codeSize=submitted.size_bytes();
        shader_info.pCode=submitted.data();
        const auto fallback=device.createShaderModule(shader_info);
        module_result=fallback.result;
        module=fallback.value;
        refined=false;
        std::printf("UB2_SHADER_EXACT fallback=previous_exact digest=%016llx\n",
            static_cast<unsigned long long>(Ub2ShaderExact::Hash(code)));
    }
    if(changed && (module_result!=vk::Result::eSuccess || !module)) {
        if(module) device.destroyShaderModule(module);
        shader_info.codeSize=code.size_bytes();
        shader_info.pCode=code.data();
        const auto fallback=device.createShaderModule(shader_info);
        module_result=fallback.result;
        module=fallback.value;
        changed=false;
        std::printf("UB2_SHADER_EXACT fallback=original digest=%016llx\n",
                    static_cast<unsigned long long>(Ub2ShaderExact::Hash(code)));
    }
#endif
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
        static const bool matrix_enabled=[] {
            const char* opt=std::getenv("GOW3_UB2_MATRIX");
            return opt && opt[0]=='1';
        }();
        std::shared_ptr<const Ub2Matrix::Candidate> matrix;
        if(matrix_enabled && changed) {
            auto candidate=Ub2Matrix::Rewrite(submitted);
            if(!candidate.words.empty())
                matrix=std::make_shared<const Ub2Matrix::Candidate>(std::move(candidate));
        }
        std::scoped_lock lock{ub2_shader_mutex};
        ub2_shader_classes.insert_or_assign(static_cast<VkShaderModule>(module),
            Ub2ShaderProperties{type, color_exports_only, independent_wave, changed,changed&&refined,std::move(matrix)});
        if(changed && ub2_exact_reported.insert(Ub2ShaderExact::Hash(code)).second) {
            std::printf("UB2_SHADER_EXACT digest=%016llx removed=%u early_sums=%u words=%zu->%zu\n",
                static_cast<unsigned long long>(Ub2ShaderExact::Hash(code)),
                exact.removed,exact.early_sums,code.size(),exact.words.size());
        }
    }
#endif
    return module;
}

} // namespace Vulkan
