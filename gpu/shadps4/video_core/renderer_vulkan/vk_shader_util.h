// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>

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
void ReportUb2ShaderCost(vk::ShaderModule module, u64 guest_hash, u32 stage);
u64 GetUb2ShaderDigest(vk::ShaderModule module);
void ReportUb2DriverStats(vk::Device device, const vk::GraphicsPipelineCreateInfo& info,
                          u64 pipeline_id, u64 vs, u64 ps, bool coarse);

} // namespace Vulkan
