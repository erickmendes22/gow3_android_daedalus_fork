// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>
#include <memory>
#include "video_core/renderer_vulkan/ub2_matrix_exact.h"

#include "common/types.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/ub2_vrs_policy.h"

namespace Vulkan {

/**
 * @brief Creates a vulkan shader module from SPIR-V bytecode.
 * @param code The SPIR-V bytecode data.
 * @param device The vulkan device handle
 */
vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device);
Ub2Vrs::FragmentClass GetUb2VrsFragmentClass(vk::ShaderModule module);
bool IsUb2ColorExportsOnly(vk::ShaderModule module);
bool IsUb2IndependentGraphicsWave(vk::ShaderModule module);
bool IsUb2ShaderExactOptimized(vk::ShaderModule module);
std::shared_ptr<const Ub2Matrix::Candidate> GetUb2MatrixCandidate(vk::ShaderModule module);
bool IsUb2ShaderRefined(vk::ShaderModule module);

} // namespace Vulkan
