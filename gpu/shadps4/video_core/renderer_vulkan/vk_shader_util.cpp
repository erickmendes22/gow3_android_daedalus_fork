// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_mali_early_z.h"
#include "video_core/renderer_vulkan/ub2_shader_exact.h"
#include "video_core/renderer_vulkan/ub2_matrix_exact.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace Vulkan {

vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device, bool allow_failure) {
    // The renderer routinely loads SPIR-V from the existing shader cache.
    // Apply this safe, optional mobile optimization *after* cache loading so
    // its activation never invalidates the user's 1300+ compiled programs.
    // Only opaque, side-effect-free fragment programs receive EarlyFragmentTests.
    // This can reject hidden fragments before expensive texture/ALU work on
    // tile-based Mali GPUs; driver may independently choose early Z anyway.
    const auto original = code;
    std::vector<u32> early_z_code;
    std::vector<u32> exact_code;
    std::vector<u32> refined_code;
#ifdef __ANDROID__
    static const bool mali_early_z = [] {
        const char* option = std::getenv("GOW3_MALI_GPU_EARLY_Z");
        return std::getenv("GOW3_MALI_CPU_PRESENT") != nullptr &&
               (!option || option[0] != '0');
    }();
    // CPU backend independent: exact digests and structural checks are the
    // admission criteria. Unknown shader variants remain unmodified.
    static const bool exact_enabled = [] {
        const char* option = std::getenv("GOW3_MALI_SHADER_EXACT");
        return option && option[0] == '1';
    }();
    if (exact_enabled) {
        auto exact = Ub2ShaderExact::Optimize(code);
        exact_code = std::move(exact.words);
        if (!exact_code.empty()) code = exact_code;
        auto color = Ub2Matrix::ColorExact(code);
        if (!color.words.empty()) {
            refined_code = std::move(color.words);
        } else if (exact_code.empty()) {
            refined_code = Ub2Matrix::DepthResolve(code);
        }
        if (!refined_code.empty()) code = refined_code;
        // The vertex matrix rewrite is intentionally not selected here:
        // it requires draw-time descriptor-range and alignment guards.
    }
    if (mali_early_z && MaliEarlyZ::Transform(code, early_z_code)) {
        code = early_z_code;
    }
#endif
    vk::ShaderModuleCreateInfo shader_info = {
        .codeSize = code.size() * sizeof(u32),
        .pCode = code.data(),
    };

    auto [module_result, module] = device.createShaderModule(shader_info);
    // Retry the preceding Mali shader path on optimizer module rejection.
    // Never retry after DeviceLost or OOM; those are not shader rejections.
    if ((!exact_code.empty() || !refined_code.empty()) &&
        (module_result == vk::Result::eErrorInvalidShaderNV ||
         (module_result == vk::Result::eSuccess && !module))) {
        if (module) device.destroyShaderModule(module);
        code = original;
        early_z_code.clear();
#ifdef __ANDROID__
        if (mali_early_z && MaliEarlyZ::Transform(code, early_z_code)) code = early_z_code;
#endif
        shader_info.codeSize = code.size_bytes();
        shader_info.pCode = code.data();
        auto fallback = device.createShaderModule(shader_info);
        module_result = fallback.result;
        module = fallback.value;
        std::fprintf(stderr, "GOW3_MALI_SHADER_EXACT fallback=original\n");
    } else if ((!exact_code.empty() || !refined_code.empty()) &&
               module_result == vk::Result::eSuccess && module) {
        std::printf("GOW3_MALI_SHADER_EXACT digest=%016llx words=%zu->%zu\n",
            static_cast<unsigned long long>(Ub2ShaderExact::Hash(original)), original.size(), code.size());
    }
    if (allow_failure && module_result != vk::Result::eSuccess) return {};
    ASSERT_MSG(module_result == vk::Result::eSuccess, "Failed to compile SPIR-V shader: {}",
               vk::to_string(module_result));
    return module;
}

} // namespace Vulkan
