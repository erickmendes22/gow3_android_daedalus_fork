// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <utility>
#include <boost/container/small_vector.hpp>

#include "common/assert.h"
#include "shader_recompiler/backend/spirv/emit_spirv_discard_frag.h"
#include "shader_recompiler/backend/spirv/emit_spirv_quad_rect.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"
#include "video_core/renderer_vulkan/vk_blend_rewrite.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_serialization.h"
#include "common/elf_info.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/ub2_qcom_gpu_policy.h"
#include <cstdio>

namespace Vulkan {

using Shader::Backend::SPIRV::AuxShaderType;

// gow3: where pipeline construction time goes (reported when the background warm-up ends).
std::atomic<u64> g_gow3_pipeline_total_ns, g_gow3_pipeline_driver_ns;
std::atomic<u32> g_gow3_pipelines_built;
namespace {
using Clock = std::chrono::steady_clock;
u64 NsSince(Clock::time_point start) {
    return u64(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}
} // namespace

static constexpr std::array LogicalStageToStageBit = {
    vk::ShaderStageFlagBits::eFragment,
    vk::ShaderStageFlagBits::eTessellationControl,
    vk::ShaderStageFlagBits::eTessellationEvaluation,
    vk::ShaderStageFlagBits::eVertex,
    vk::ShaderStageFlagBits::eGeometry,
    vk::ShaderStageFlagBits::eCompute,
};

GraphicsPipeline::GraphicsPipeline(
    const Instance& instance, Scheduler& scheduler, DescriptorHeap& desc_heap,
    const Shader::Profile& profile, const GraphicsPipelineKey& key_,
    vk::PipelineCache pipeline_cache, std::span<const Shader::Info*, MaxShaderStages> infos,
    std::span<const Shader::RuntimeInfo, MaxShaderStages> runtime_infos,
    std::optional<const Shader::Gcn::FetchShaderData> fetch_shader_,
    std::span<const vk::ShaderModule> modules, SerializationSupport& sdata, bool preloading)
    : Pipeline{instance, scheduler, desc_heap, profile, pipeline_cache}, key{key_},
      fetch_shader{std::move(fetch_shader_)} {
    const auto started = Clock::now();
    const vk::Device device = instance.GetDevice();
    std::ranges::copy(infos, stages.begin());
    if (!preloading && profile.uniform_buffer_level) {
        for (const auto* stage : stages) {
            if (!stage) {
                continue;
            }
            auto& mask = sdata.uniform_buffer_masks[u32(stage->sw_stage)];
            const u32 slots = std::min<u32>(profile.uniform_buffer_slots, stage->buffers.size());
            for (u32 i = 0; i < slots; ++i) {
                const auto& desc = stage->buffers[i];
                if (Shader::UniformBufferSizeLog2(profile, *stage, desc, desc.GetSharp(*stage), i)) {
                    mask |= u16{1} << i;
                }
            }
        }
    }
    uniform_buffer_masks = sdata.uniform_buffer_masks;
    const auto desc_bindings = BuildDescSetLayout();
    const auto debug_str = GetDebugString();

    const vk::PushConstantRange push_constants = {
        .stageFlags = AllGraphicsStageBits,
        .offset = 0,
        .size = sizeof(Shader::PushData),
    };

    const vk::DescriptorSetLayout set_layout = *desc_layout;
    const vk::PipelineLayoutCreateInfo layout_info = {
        .setLayoutCount = 1U,
        .pSetLayouts = &set_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push_constants,
    };
    auto [layout_result, layout] = instance.GetDevice().createPipelineLayoutUnique(layout_info);
    ASSERT_MSG(layout_result == vk::Result::eSuccess,
               "Failed to create graphics pipeline layout: {}", vk::to_string(layout_result));
    pipeline_layout = std::move(layout);
    SetObjectName(device, *pipeline_layout, "Graphics PipelineLayout {}", debug_str);
    BuildUb2PushTemplate(desc_bindings);

    if (!preloading) {
        VertexInputs<AmdGpu::Buffer> guest_buffers;
        if (!instance.IsVertexInputDynamicState()) {
            const auto& vs_info = runtime_infos[u32(Shader::SwStage::Vertex)].sw.vs;
            GetVertexInputs(sdata.vertex_attributes, sdata.vertex_bindings, sdata.divisors,
                            guest_buffers, vs_info.step_rate_0, vs_info.step_rate_1);
        }
    }

    const vk::PipelineVertexInputDivisorStateCreateInfo divisor_state = {
        .vertexBindingDivisorCount = static_cast<u32>(sdata.divisors.size()),
        .pVertexBindingDivisors = sdata.divisors.data(),
    };

    const vk::PipelineVertexInputStateCreateInfo vertex_input_info = {
        .pNext = sdata.divisors.empty() ? nullptr : &divisor_state,
        .vertexBindingDescriptionCount = static_cast<u32>(sdata.vertex_bindings.size()),
        .pVertexBindingDescriptions = sdata.vertex_bindings.data(),
        .vertexAttributeDescriptionCount = static_cast<u32>(sdata.vertex_attributes.size()),
        .pVertexAttributeDescriptions = sdata.vertex_attributes.data(),
    };

    const auto topology = LiverpoolToVK::PrimitiveType(key.prim_type);
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly = {
        .topology = topology,
    };

    const bool is_rect_list = key.prim_type == AmdGpu::PrimitiveType::RectList;
    const bool is_quad_list = key.prim_type == AmdGpu::PrimitiveType::QuadList;
    const vk::PipelineTessellationStateCreateInfo tessellation_state = {
        .patchControlPoints = is_rect_list ? 3U : (is_quad_list ? 4U : key.patch_control_points),
    };

    vk::StructureChain raster_chain = {
        vk::PipelineRasterizationStateCreateInfo{
            .depthClampEnable = key.depth_clamp_enable &&
                                (!key.depth_clip_enable || instance.IsDepthClipEnableSupported()),
            .rasterizerDiscardEnable = false,
            .polygonMode = LiverpoolToVK::PolygonMode(key.polygon_mode),
            .lineWidth = 1.0f,
        },
        vk::PipelineRasterizationProvokingVertexStateCreateInfoEXT{
            .provokingVertexMode = key.provoking_vtx_last == AmdGpu::ProvokingVtxLast::First
                                       ? vk::ProvokingVertexModeEXT::eFirstVertex
                                       : vk::ProvokingVertexModeEXT::eLastVertex,
        },
        vk::PipelineRasterizationDepthClipStateCreateInfoEXT{
            .depthClipEnable = key.depth_clip_enable,
        },
    };

    if (!instance.IsProvokingVertexSupported()) {
        raster_chain.unlink<vk::PipelineRasterizationProvokingVertexStateCreateInfoEXT>();
    }
    if (!instance.IsDepthClipEnableSupported()) {
        raster_chain.unlink<vk::PipelineRasterizationDepthClipStateCreateInfoEXT>();
    }

    if (!preloading) {
        const auto& fs_info = runtime_infos[u32(Shader::SwStage::Fragment)].hw.fs;
        sdata.multisampling = {
            .rasterizationSamples = LiverpoolToVK::NumSamples(
                key.num_samples, instance.GetColorSampleCounts() & instance.GetDepthSampleCounts()),
            .sampleShadingEnable =
                fs_info.addr_flags.persp_sample_ena || fs_info.addr_flags.linear_sample_ena,
        };
    }

    const vk::PipelineViewportDepthClipControlCreateInfoEXT clip_control = {
        .negativeOneToOne = key.clip_space == AmdGpu::ClipSpace::MinusWToW,
    };

    const vk::PipelineViewportStateCreateInfo viewport_info = {
        .pNext = instance.IsDepthClipControlSupported() ? &clip_control : nullptr,
    };

    boost::container::static_vector<vk::DynamicState, 32> dynamic_states = {
        vk::DynamicState::eViewportWithCount,  vk::DynamicState::eScissorWithCount,
        vk::DynamicState::eBlendConstants,     vk::DynamicState::eDepthTestEnable,
        vk::DynamicState::eDepthWriteEnable,   vk::DynamicState::eDepthCompareOp,
        vk::DynamicState::eDepthBiasEnable,    vk::DynamicState::eDepthBias,
        vk::DynamicState::eStencilTestEnable,  vk::DynamicState::eStencilReference,
        vk::DynamicState::eStencilCompareMask, vk::DynamicState::eStencilWriteMask,
        vk::DynamicState::eStencilOp,          vk::DynamicState::eCullMode,
        vk::DynamicState::eFrontFace,          vk::DynamicState::eRasterizerDiscardEnable,
        vk::DynamicState::eLineWidth,          vk::DynamicState::ePrimitiveRestartEnable,
    };

    if (instance.IsDepthBoundsSupported()) {
        dynamic_states.push_back(vk::DynamicState::eDepthBoundsTestEnable);
        dynamic_states.push_back(vk::DynamicState::eDepthBounds);
    }
    if (instance.IsDynamicColorWriteMaskSupported()) {
        dynamic_states.push_back(vk::DynamicState::eColorWriteMaskEXT);
    }
    if (instance.IsVertexInputDynamicState()) {
        dynamic_states.push_back(vk::DynamicState::eVertexInputEXT);
    } else if (!sdata.vertex_bindings.empty()) {
        dynamic_states.push_back(vk::DynamicState::eVertexInputBindingStride);
    }

    ub2_host_samples = static_cast<u32>(sdata.multisampling.rasterizationSamples);
    if (instance.IsUb2VrsSupported()) {
        const auto stage = u32(Shader::SwStage::Fragment);
        const auto* ps = infos[stage];
        const auto type = GetUb2VrsFragmentClass(modules[stage]);
        // Color-only, opaque triangle geometry; no mask/depth exports,
        // discard, storage writes or subgroup-dependent fragment programs.
        // FragCoord is allowed only in this scene geometry tier (VRS trades
        // per-pixel shading fidelity for throughput). 1 keeps it native.
        static const bool allow_position = [] {
            const char* mode = std::getenv("GOW3_UB2_VRS");
            return !mode || mode[0] != '1';
        }();
        // Extend the existing position-safe opaque scene tier to two RGBA8
        // targets. Both attachments must be unblended; depth and all draw
        // guards remain identical to single-target VRS. Mode 1 stays strict.
        const auto opaque_color = [&](u32 cb) {
            const auto& color = key.color_buffers[cb];
            return color.data_format == AmdGpu::DataFormat::Format8_8_8_8 &&
                   (color.num_format == AmdGpu::NumberFormat::Unorm ||
                    color.num_format == AmdGpu::NumberFormat::Srgb) &&
                   !key.blend_controls[cb].enable;
        };
        const bool single = key.num_color_attachments == 1 && key.mrt_mask == 1 &&
                            opaque_color(0) && Ub2Vrs::AllowsCoarse(type, allow_position);
        static const bool extended_vrs=[] {
            const char* opt=std::getenv("GOW3_UB2_VRS_EXTENDED");
            return opt&&opt[0]=='1'; // FP16 tier had no eligible draws in the latest traces
        }();
        const auto opaque_fp16=[&](u32 cb) {
            const auto& color=key.color_buffers[cb];
            return color.data_format==AmdGpu::DataFormat::Format16_16_16_16 &&
                   color.num_format==AmdGpu::NumberFormat::Float &&
                   !key.blend_controls[cb].enable;
        };
        const bool extended=allow_position && extended_vrs && scheduler.Ub2BindingMemoEnabled() &&
            type==Ub2Vrs::FragmentClass::Color && key.num_color_attachments==1 &&
            key.mrt_mask==1 && opaque_fp16(0);
        const bool dual = allow_position && key.num_color_attachments == 2 && key.mrt_mask == 3 &&
                          Ub2Vrs::AllowsCoarse(type, allow_position) &&
                          opaque_color(0) && opaque_color(1);
        static const bool effect_vrs=[] {
            const char* opt=std::getenv("GOW3_UB2_EFFECT_VRS");
            return opt&&opt[0]=='1';
        }();
        const bool rgba8=key.num_color_attachments==1 && key.mrt_mask==1 &&
            key.color_buffers[0].data_format==AmdGpu::DataFormat::Format8_8_8_8 &&
            (key.color_buffers[0].num_format==AmdGpu::NumberFormat::Unorm ||
             key.color_buffers[0].num_format==AmdGpu::NumberFormat::Srgb);
        // Optional coarse shading of actual blended geometry, not a change
        // in particle count. Only verified color exports with no side effects.
        const bool effects=effect_vrs && allow_position && scheduler.Ub2BindingMemoEnabled() &&
            type==Ub2Vrs::FragmentClass::Color && IsUb2ColorExportsOnly(modules[stage]) &&
            rgba8 && key.blend_controls[0].enable &&
            !sdata.multisampling.alphaToCoverageEnable && !sdata.multisampling.alphaToOneEnable;
        // Exact advertised sample count; preserve attachment samples and coverage.
        const char* msaa_opt = std::getenv("GOW3_UB2_MSAA_VRS");
        const bool allow_msaa = !(msaa_opt && msaa_opt[0] == '0') &&
            instance.GetDriverID() == vk::DriverId::eQualcommProprietary &&
            scheduler.Ub2BindingMemoEnabled() && (single || dual) && !effects && !extended;
        const bool uniform_samples = key.depth_samples == key.num_samples &&
            std::ranges::all_of(key.color_samples, [&](u8 n) {
                return n == 0 || n == key.num_samples;
            });
        const bool rate_ok = Ub2Vrs::RateCompatible(instance.Ub2Vrs2x2SampleMask(),
            key.num_samples, ub2_host_samples, uniform_samples, allow_msaa,
            bool(sdata.multisampling.sampleShadingEnable),
            bool(sdata.multisampling.alphaToCoverageEnable) ||
                bool(sdata.multisampling.alphaToOneEnable),
            sdata.multisampling.pSampleMask != nullptr);
        ub2_vrs_reject = 0;
        if (!ps) ub2_vrs_reject |= 1u << 1;
        if (!(single || dual || extended || effects)) ub2_vrs_reject |= 1u << 2;
        if (!rate_ok) ub2_vrs_reject |= 1u << 3;
        if (key.z_format == AmdGpu::DepthBuffer::ZFormat::Invalid) ub2_vrs_reject |= 1u << 4;
        if (key.prim_type != AmdGpu::PrimitiveType::TriangleList &&
            key.prim_type != AmdGpu::PrimitiveType::TriangleStrip) ub2_vrs_reject |= 1u << 5;
        if (key.logic_op != AmdGpu::ColorControl::LogicOp::Copy) ub2_vrs_reject |= 1u << 6;
        if (key.blend_controls[0].enable && !effects) ub2_vrs_reject |= 1u << 7;
        if (key.motion_vectors) ub2_vrs_reject |= 1u << 8;
        if (sdata.multisampling.sampleShadingEnable) ub2_vrs_reject |= 1u << 9;
        if (ps && ps->uses_dma) ub2_vrs_reject |= 1u << 10;
        if (ps && std::ranges::any_of(ps->buffers, [](const auto& b) { return b.is_written; }))
            ub2_vrs_reject |= 1u << 11;
        if (ps && std::ranges::any_of(ps->images, [](const auto& i) { return i.is_written || i.is_atomic; }))
            ub2_vrs_reject |= 1u << 12;
        if (!Ub2Vrs::AllowsCoarse(type, allow_position)) ub2_vrs_reject |= 1u << 13;
        ub2_vrs_shader_safe = ub2_vrs_reject == 0;
        ub2_vrs_extended=ub2_vrs_shader_safe && (extended || effects);
        ub2_vrs_effects=ub2_vrs_shader_safe && effects;
        // Both variants bake their fragment rate. Draws select a handle,
        // avoiding a driver dynamic-state call for every eligible draw.
    }

    const vk::PipelineDynamicStateCreateInfo dynamic_info = {
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };

    boost::container::static_vector<vk::PipelineShaderStageCreateInfo, MaxShaderStages>
        shader_stages;
    auto stage = u32(Shader::SwStage::Vertex);
    if (infos[stage]) {
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eVertex,
            .module = modules[stage],
            .pName = "main",
        });
    }
    stage = u32(Shader::SwStage::Geometry);
    if (infos[stage]) {
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eGeometry,
            .module = modules[stage],
            .pName = "main",
        });
    }
    stage = u32(Shader::SwStage::TessellationControl);
    if (infos[stage]) {
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eTessellationControl,
            .module = modules[stage],
            .pName = "main",
        });
    } else if (is_rect_list || is_quad_list) {
        const auto type = is_quad_list ? AuxShaderType::QuadListTCS : AuxShaderType::RectListTCS;
        if (!preloading) {
            const auto& fs_info = runtime_infos[u32(Shader::SwStage::Fragment)].hw.fs;
            sdata.tcs = Shader::Backend::SPIRV::EmitAuxilaryTessShader(type, fs_info);
        }
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eTessellationControl,
            .module = CompileSPV(sdata.tcs, instance.GetDevice()),
            .pName = "main",
        });
    }
    stage = u32(Shader::SwStage::TessellationEval);
    if (infos[stage]) {
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eTessellationEvaluation,
            .module = modules[stage],
            .pName = "main",
        });
    } else if (is_rect_list || is_quad_list) {
        if (!preloading) {
            const auto& fs_info = runtime_infos[u32(Shader::SwStage::Fragment)].hw.fs;
            sdata.tes = Shader::Backend::SPIRV::EmitAuxilaryTessShader(
                AuxShaderType::PassthroughTES, fs_info);
        }
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eTessellationEvaluation,
            .module = CompileSPV(sdata.tes, instance.GetDevice()),
            .pName = "main",
        });
    }
    stage = u32(Shader::SwStage::Fragment);
    const auto* ps = infos[stage];
    const auto original_fragment = modules[stage];
#ifdef __ANDROID__
    const char* depth_opt = std::getenv("GOW3_UB2_DEPTH_ONLY");
    const char* low_memory = std::getenv("GOW3_ANDROID_8GB_MEMORY");
    const char* draw_pipe = std::getenv("GOW3_DRAW_PIPE");
    const bool qcom_qualified = Ub2QcomGpu::Qualified(std::getenv("BB_AOT") != nullptr,
        instance.GetDriverID() == vk::DriverId::eQualcommProprietary,
        instance.SupportsSparseBuffers(), low_memory && low_memory[0] == '1',
        std::getenv("GOW3_ARENA_PAGE_MB") || (draw_pipe && draw_pipe[0] == '1'),
        instance.GetModelName());
    // These key members are populated only for real bound color targets.
    // Zero samples plus zero write masks prove that no color target exists.
    const bool has_color = std::ranges::any_of(key.color_samples, [](u8 n) { return n != 0; }) ||
        std::ranges::any_of(key.write_masks, [](auto mask) { return bool(mask); });
    const bool side_effects = !ps || ps->uses_dma ||
        std::ranges::any_of(ps->buffers, [](const auto& b) { return b.is_written; }) ||
        std::ranges::any_of(ps->images, [](const auto& i) { return i.is_written || i.is_atomic; });
    // Do not trust transient shader metadata on warm-up. The SPIR-V classifier
    // runs on the loaded module too and rejects all depth/coverage exports.
    ub2_depth_only = ps && Ub2QcomGpu::DepthOnlyPipeline(
        qcom_qualified && !(depth_opt && depth_opt[0] == '0'),
        key.z_format != AmdGpu::DepthBuffer::ZFormat::Invalid,
        has_color, key.num_samples == key.depth_samples &&
            key.num_samples == ub2_host_samples &&
            (key.num_samples == 1 || key.num_samples == 2 || key.num_samples == 4),
        bool(sdata.multisampling.sampleShadingEnable) ||
            bool(sdata.multisampling.alphaToCoverageEnable) ||
            bool(sdata.multisampling.alphaToOneEnable) ||
            sdata.multisampling.pSampleMask != nullptr ||
            runtime_infos[stage].hw.fs.clip_distance_emulation,
        bool(key.motion_vectors), side_effects, IsUb2ColorExportsOnly(original_fragment));
#endif
    if (ps) {
        if (!ub2_depth_only) {
            shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
                .stage = vk::ShaderStageFlagBits::eFragment,
                .module = original_fragment,
                .pName = "main",
            });
        } else {
            ub2_vrs_shader_safe = false;
            ub2_vrs_reject |= 1u << 14;
        }
    } else if (runtime_infos[u32(Shader::SwStage::Fragment)].hw.fs.clip_distance_emulation) {
        if (!preloading) {
            const auto& vs = runtime_infos[static_cast<u32>(Shader::SwStage::Vertex)].hw.vs;

            sdata.fragment = Shader::Backend::SPIRV::EmitDiscardFragmentShader(vs.outputs);
        }
        shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eFragment,
            .module = CompileSPV(sdata.fragment, instance.GetDevice()),
            .pName = "main",
        });
    }

    const vk::PipelineShaderStageRequiredSubgroupSizeCreateInfo subgroup_size_ci = {
        .requiredSubgroupSize = 64,
    };
    const vk::PipelineShaderStageRequiredSubgroupSizeCreateInfo small_subgroup_ci = {
        .requiredSubgroupSize = 32,
    };
    bool wave32_enabled=false;
#ifdef __ANDROID__
    const char* wave_opt=std::getenv("GOW3_UB2_WAVE32");
    wave32_enabled=qcom_qualified && !(wave_opt&&wave_opt[0]=='0');
#endif
    // Use wave32 only for supported graphics stages whose complete SPIR-V
    // proves it is independent of the guest's subgroup width.
    for (auto& stage : shader_stages) {
        const bool graphics_stage=stage.stage==vk::ShaderStageFlagBits::eVertex ||
            stage.stage==vk::ShaderStageFlagBits::eFragment;
        const bool can32=instance.IsSubgroupSize32Supported(stage.stage);
        const bool independent=wave32_enabled && graphics_stage && can32 &&
            IsUb2IndependentGraphicsWave(stage.module);
        const bool small_wave=wave32_enabled && graphics_stage && can32 && independent;
        if (graphics_stage) {
            const unsigned shift=stage.stage==vk::ShaderStageFlagBits::eVertex ? 0u : 8u;
            const u32 reasons=(!wave32_enabled ? 1u : 0u) | (!can32 ? 2u : 0u) |
                (wave32_enabled && can32 && !independent ? 4u : 0u);
            ub2_wave_reject |= reasons << shift;
            if (small_wave) ub2_wave_stages |= 1u << (shift / 8);
        }
        stage.pNext=small_wave ? &small_subgroup_ci :
            instance.IsSubgroupSize64Supported(stage.stage) ? &subgroup_size_ci : nullptr;
        ub2_wave32 |= small_wave;
    }

    const auto depth_format =
        instance.GetSupportedFormat(LiverpoolToVK::DepthFormat(key.z_format, key.stencil_format),
                                    vk::FormatFeatureFlagBits2::eDepthStencilAttachment);
    std::array<vk::Format, Shader::IR::NumRenderTargets> color_formats;
    for (s32 i = 0; i < key.num_color_attachments; ++i) {
        const auto& col_buf = key.color_buffers[i];
        const auto format = LiverpoolToVK::SurfaceFormat(col_buf.data_format, col_buf.num_format);
        const auto color_format =
            instance.GetSupportedFormat(format, vk::FormatFeatureFlagBits2::eColorAttachment);
        if (!instance.IsFormatSupported(color_format,
                                        vk::FormatFeatureFlagBits2::eColorAttachment)) {
            LOG_WARNING(Render_Vulkan,
                        "color buffer format {} does not support COLOR_ATTACHMENT_BIT",
                        vk::to_string(color_format));
        }
        color_formats[i] = color_format;
    }

    std::array<vk::SampleCountFlagBits, AmdGpu::NUM_COLOR_BUFFERS> color_samples;
    std::ranges::transform(key.color_samples, color_samples.begin(), [&instance](u8 num_samples) {
        return num_samples ? LiverpoolToVK::NumSamples(num_samples, instance.GetColorSampleCounts())
                           : vk::SampleCountFlagBits::e1;
    });
    const vk::AttachmentSampleCountInfoAMD mixed_samples = {
        .colorAttachmentCount = key.num_color_attachments,
        .pColorAttachmentSamples = color_samples.data(),
        .depthStencilAttachmentSamples =
            LiverpoolToVK::NumSamples(key.depth_samples, instance.GetDepthSampleCounts()),
    };

    const vk::PipelineRenderingCreateInfo pipeline_rendering_ci = {
        .pNext = instance.IsMixedDepthSamplesSupported() ? &mixed_samples : nullptr,
        .colorAttachmentCount = key.num_color_attachments,
        .pColorAttachmentFormats = color_formats.data(),
        .depthAttachmentFormat = key.z_format != AmdGpu::DepthBuffer::ZFormat::Invalid
                                     ? depth_format
                                     : vk::Format::eUndefined,
        .stencilAttachmentFormat = key.stencil_format != AmdGpu::DepthBuffer::StencilFormat::Invalid
                                       ? depth_format
                                       : vk::Format::eUndefined,
    };

    std::array<vk::PipelineColorBlendAttachmentState, AmdGpu::NUM_COLOR_BUFFERS> attachments;
    // gow3: GNM scales MIN/MAX operands, Vulkan does not (vk_blend_rewrite.h). A self-scaled
    // MIN/MAX is drawn twice: native, then this pipeline squares the destination.
    std::array<vk::PipelineColorBlendAttachmentState, AmdGpu::NUM_COLOR_BUFFERS> square_attachments;
    bool needs_square_pass = false;
    for (u32 i = 0; i < key.num_color_attachments; i++) {
        const auto& control = key.blend_controls[i];
        const auto target_format = key.color_buffers[i].num_format;
        BlendEquation color_equation{control.color_src_factor, control.color_func,
                                     control.color_dst_factor};
        BlendEquation alpha_equation{
            control.separate_alpha_blend ? control.alpha_src_factor : control.color_src_factor,
            control.separate_alpha_blend ? control.alpha_func : control.color_func,
            control.separate_alpha_blend ? control.alpha_dst_factor : control.color_dst_factor};
        const auto color_rewrite =
            RewriteScaledMinMaxBlend(color_equation, target_format, BlendChannel::Color);
        const auto alpha_rewrite =
            RewriteScaledMinMaxBlend(alpha_equation, target_format, BlendChannel::Alpha);
        const bool writes_color = bool(key.write_masks[i] & (vk::ColorComponentFlagBits::eR |
                                                             vk::ColorComponentFlagBits::eG |
                                                             vk::ColorComponentFlagBits::eB));
        const bool writes_alpha = bool(key.write_masks[i] & vk::ColorComponentFlagBits::eA);
        if (control.enable &&
            ((writes_color && color_rewrite == BlendRewriteResult::Unsupported) ||
             (writes_alpha && alpha_rewrite == BlendRewriteResult::Unsupported))) {
            LOG_WARNING(Render_Vulkan,
                        "Scaled MIN/MAX blend on attachment {} has no Vulkan equivalent "
                        "(format {}, color {}/{}/{}, alpha {}/{}/{})",
                        i, u32(target_format), u32(color_equation.src_factor),
                        u32(color_equation.function), u32(color_equation.dst_factor),
                        u32(alpha_equation.src_factor), u32(alpha_equation.function),
                        u32(alpha_equation.dst_factor));
        }
        const bool square_color =
            control.enable && writes_color && color_rewrite == BlendRewriteResult::Squared;
        const bool square_alpha =
            control.enable && writes_alpha && alpha_rewrite == BlendRewriteResult::Squared;
        needs_square_pass |= square_color || square_alpha;

        const auto src_color = LiverpoolToVK::BlendFactor(color_equation.src_factor);
        const auto dst_color = LiverpoolToVK::BlendFactor(color_equation.dst_factor);

        attachments[i] = vk::PipelineColorBlendAttachmentState{
            .blendEnable = control.enable,
            .srcColorBlendFactor = src_color,
            .dstColorBlendFactor = dst_color,
            .colorBlendOp = LiverpoolToVK::BlendOp(color_equation.function),
            .srcAlphaBlendFactor = LiverpoolToVK::BlendFactor(alpha_equation.src_factor),
            .dstAlphaBlendFactor = LiverpoolToVK::BlendFactor(alpha_equation.dst_factor),
            .alphaBlendOp = LiverpoolToVK::BlendOp(alpha_equation.function),
            .colorWriteMask =
                instance.IsDynamicColorWriteMaskSupported()
                    ? vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA
                    : key.write_masks[i],
        };
        square_attachments[i] = vk::PipelineColorBlendAttachmentState{
            .blendEnable = true,
            .srcColorBlendFactor = vk::BlendFactor::eZero,
            .dstColorBlendFactor = square_color ? vk::BlendFactor::eDstColor : vk::BlendFactor::eOne,
            .colorBlendOp = vk::BlendOp::eAdd,
            .srcAlphaBlendFactor = vk::BlendFactor::eZero,
            .dstAlphaBlendFactor = square_alpha ? vk::BlendFactor::eDstAlpha : vk::BlendFactor::eOne,
            .alphaBlendOp = vk::BlendOp::eAdd,
            .colorWriteMask = attachments[i].colorWriteMask,
        };

        // On GCN GPU there is an additional mask which allows to control color components exported
        // from a pixel shader. A situation possible, when the game may mask out the alpha channel,
        // while it is still need to be used in blending ops. For such cases, HW will default alpha
        // to 1 and perform the blending, while shader normally outputs 0 in the last component.
        // Unfortunatelly, Vulkan doesn't provide any control on blend inputs, so below we detecting
        // such cases and override alpha value in order to emulate HW behaviour.
        const auto has_alpha_masked_out =
            (key.cb_shader_mask.GetMask(i) & AmdGpu::ColorBufferMask::ComponentA) == 0;
        const auto has_src_alpha_in_src_blend = src_color == vk::BlendFactor::eSrcAlpha ||
                                                src_color == vk::BlendFactor::eOneMinusSrcAlpha;
        const auto has_src_alpha_in_dst_blend = dst_color == vk::BlendFactor::eSrcAlpha ||
                                                dst_color == vk::BlendFactor::eOneMinusSrcAlpha;
        if (has_alpha_masked_out && has_src_alpha_in_src_blend) {
            attachments[i].srcColorBlendFactor = src_color == vk::BlendFactor::eSrcAlpha
                                                     ? vk::BlendFactor::eOne
                                                     : vk::BlendFactor::eZero; // 1-A
        }
        if (has_alpha_masked_out && has_src_alpha_in_dst_blend) {
            attachments[i].dstColorBlendFactor = dst_color == vk::BlendFactor::eSrcAlpha
                                                     ? vk::BlendFactor::eOne
                                                     : vk::BlendFactor::eZero; // 1-A
        }
    }

    const vk::PipelineColorBlendStateCreateInfo color_blending = {
        .logicOpEnable =
            instance.IsLogicOpSupported() && key.logic_op != AmdGpu::ColorControl::LogicOp::Copy,
        .logicOp = LiverpoolToVK::LogicOp(key.logic_op),
        .attachmentCount = key.num_color_attachments,
        .pAttachments = attachments.data(),
        .blendConstants = std::array{1.0f, 1.0f, 1.0f, 1.0f},
    };

    // Required by spec unless VK_EXT_extended_dynamic_state3 is supported.
    // In practice, we use dynamic state for all of it.
    constexpr vk::PipelineDepthStencilStateCreateInfo depth_stencil_info = {};

    // Vulkan-Hpp's ArrayWrapper1D does not accept two scalar arguments.
    // Initialize via indexed assignment (supported by both std::array and
    // ArrayWrapper1D) rather than aggregate-initializing its wrapper.
    vk::PipelineFragmentShadingRateStateCreateInfoKHR shading_rate_ci{};
    shading_rate_ci.pNext = &pipeline_rendering_ci;
    shading_rate_ci.fragmentSize = vk::Extent2D{1, 1};
    shading_rate_ci.combinerOps[0] = vk::FragmentShadingRateCombinerOpKHR::eKeep;
    shading_rate_ci.combinerOps[1] = vk::FragmentShadingRateCombinerOpKHR::eKeep;
    vk::GraphicsPipelineCreateInfo pipeline_info = {
        .pNext = instance.IsUb2VrsSupported() ? static_cast<const void*>(&shading_rate_ci)
                                             : static_cast<const void*>(&pipeline_rendering_ci),
        .stageCount = static_cast<u32>(shader_stages.size()),
        .pStages = shader_stages.data(),
        .pVertexInputState = !instance.IsVertexInputDynamicState() ? &vertex_input_info : nullptr,
        .pInputAssemblyState = &input_assembly,
        .pTessellationState = &tessellation_state,
        .pViewportState = &viewport_info,
        .pRasterizationState = &raster_chain.get(),
        .pMultisampleState = &sdata.multisampling,
        .pDepthStencilState =
            !instance.IsExtendedDynamicState3Supported() ? &depth_stencil_info : nullptr,
        .pColorBlendState = &color_blending,
        .pDynamicState = &dynamic_info,
        .layout = *pipeline_layout,
    };

    auto binary_directory = Common::FS::GetUserPath(Common::FS::PathType::CacheDir) /
        Common::ElfInfo::Instance().GameSerial() / "pipeline-binaries";
#ifdef __ANDROID__
    if (std::ranges::any_of(shader_stages, [](const auto& s) {
            return IsUb2ShaderExactOptimized(s.module);
        })) binary_directory /= "ub2-exact-v1";
    if (std::ranges::any_of(shader_stages, [](const auto& s) {
            return IsUb2ShaderRefined(s.module);
        })) binary_directory /= "ub2-refined-v1";
#endif
    auto [pipeline_result, pipe] =
        CreateCachedGraphicsPipeline(device, pipeline_cache, pipeline_info, key,
                                     instance.GetPipelineBinaryGlobalKey(), binary_directory);
    if ((ub2_depth_only || ub2_wave32) && (pipeline_result != vk::Result::eSuccess || !pipe)) {
        if (ub2_depth_only) {
            shader_stages.emplace_back(vk::PipelineShaderStageCreateInfo{
                .stage=vk::ShaderStageFlagBits::eFragment,.module=original_fragment,.pName="main",
            });
        }
        ub2_depth_only=false;
        ub2_wave32=false;
        ub2_wave_stages=0;
        ub2_wave_reject |= 1u << 16;
        for (auto& stage:shader_stages)
            stage.pNext=instance.IsSubgroupSize64Supported(stage.stage)?&subgroup_size_ci:nullptr;
        pipeline_info.stageCount=static_cast<u32>(shader_stages.size());
        pipeline_info.pStages=shader_stages.data();
        auto fallback=CreateCachedGraphicsPipeline(device,pipeline_cache,pipeline_info,key,
            instance.GetPipelineBinaryGlobalKey(),binary_directory);
        pipeline_result=fallback.result;
        pipe=std::move(fallback.value);
    }
    if (ub2_depth_only)
        std::printf("UB2_DEPTH_ONLY_PIPELINE hash=%016llx\n",
                    static_cast<unsigned long long>(ps->pgm_hash));
    ASSERT_MSG(pipeline_result == vk::Result::eSuccess, "Failed to create graphics pipeline: {}",
               vk::to_string(pipeline_result));
    pipeline = std::move(pipe);
    SetObjectName(device, *pipeline, "Graphics Pipeline {}", debug_str);

    if (ub2_vrs_shader_safe && !needs_square_pass) {
        // Exactly the same shaders, layout and attachment state. Only the
        // baked shading rate differs. The driver's pipeline-binary key
        // incorporates the complete create info, including this rate.
        auto coarse_rate_ci = shading_rate_ci;
        coarse_rate_ci.fragmentSize = vk::Extent2D{2, 2};
        auto coarse_info = pipeline_info;
        coarse_info.pNext = &coarse_rate_ci;
        auto [coarse_result, coarse] =
            CreateCachedGraphicsPipeline(device, pipeline_cache, coarse_info, key,
                                         instance.GetPipelineBinaryGlobalKey(), binary_directory);
        if (coarse_result == vk::Result::eSuccess && coarse) {
            ub2_coarse_pipeline = std::move(coarse);
        } else {
            // No dynamic state is required on the original 1x1 pipeline.
            // Fail open to native shading on a driver rejecting this variant.
            ub2_vrs_shader_safe = false;
            ub2_vrs_reject |= 1u << 15;
            LOG_WARNING(Render_Vulkan, "UB2 VRS static 2x2 variant unavailable: {}",
                        vk::to_string(coarse_result));
        }
    } else {
        ub2_vrs_shader_safe = false;
        if (needs_square_pass) ub2_vrs_reject |= 1u << 16;
    }

    if (needs_square_pass) {
        auto square_blending = color_blending;
        square_blending.logicOpEnable = false;
        square_blending.pAttachments = square_attachments.data();
        auto square_info = pipeline_info;
        square_info.pColorBlendState = &square_blending;
        auto [square_result, square] =
            CreateCachedGraphicsPipeline(device, pipeline_cache, square_info, key,
                                         instance.GetPipelineBinaryGlobalKey(), binary_directory);
        ASSERT_MSG(square_result == vk::Result::eSuccess,
                   "Failed to create the squaring pipeline: {}", vk::to_string(square_result));
        square_pipeline = std::move(square);
        SetObjectName(device, *square_pipeline, "Graphics Pipeline {} squaring pass", debug_str);
    }
#ifdef __ANDROID__
    if(qcom_qualified && scheduler.Ub2BindingMemoEnabled() && !needs_square_pass &&
       !key.motion_vectors) {
        auto variant_stages=shader_stages;
        const auto vertex=std::ranges::find_if(variant_stages,[](const auto& stage){
            return stage.stage==vk::ShaderStageFlagBits::eVertex;
        });
        if(vertex!=variant_stages.end()) {
            if(const auto candidate=GetUb2MatrixCandidate(vertex->module)) {
                const vk::ShaderModuleCreateInfo module_ci{
                    .codeSize=candidate->words.size()*sizeof(u32),
                    .pCode=candidate->words.data(),
                };
                auto [module_status,matrix_module]=device.createShaderModuleUnique(module_ci);
                if(module_status==vk::Result::eSuccess && matrix_module) {
                    vertex->module=*matrix_module;
                    auto matrix_info=pipeline_info;
                    matrix_info.pStages=variant_stages.data();
                    const auto directory=binary_directory/"ub2-matrix-v1";
                    auto [status,alternative]=CreateCachedGraphicsPipeline(device,pipeline_cache,
                        matrix_info,key,instance.GetPipelineBinaryGlobalKey(),directory);
                    if(status==vk::Result::eSuccess && alternative) {
                        ub2_matrix_pipeline=std::move(alternative);
                        ub2_matrix_guards=candidate->guards;
                        if(ub2_coarse_pipeline) {
                            auto coarse_rate=shading_rate_ci;
                            coarse_rate.fragmentSize=vk::Extent2D{2,2};
                            matrix_info.pNext=&coarse_rate;
                            auto [coarse_status,alternative_coarse]=CreateCachedGraphicsPipeline(
                                device,pipeline_cache,matrix_info,key,instance.GetPipelineBinaryGlobalKey(),directory);
                            if(coarse_status==vk::Result::eSuccess && alternative_coarse)
                                ub2_matrix_coarse_pipeline=std::move(alternative_coarse);
                        }
                        std::printf("UB2_MATRIX_PIPELINE groups=%u guards=%zu coarse=%u\n",
                            candidate->groups,ub2_matrix_guards.size(),unsigned(bool(ub2_matrix_coarse_pipeline)));
                    }
                }
            }
        }
    }
#endif
    g_gow3_pipeline_total_ns += NsSince(started);
    ++g_gow3_pipelines_built;
}

vk::Pipeline GraphicsPipeline::Ub2GuardedHandle(bool coarse,const DescriptorWrites& writes,
                                                 const Shader::PushData& push) const noexcept {
    const auto original=coarse?Ub2CoarseHandle():Handle();
    const auto& alternate=coarse?ub2_matrix_coarse_pipeline:ub2_matrix_pipeline;
    if(!alternate || ub2_matrix_guards.empty())return original;
    static_assert(Shader::PushData::BufOffsetIndex==8);
    for(const auto& g:ub2_matrix_guards) {
        if(g.binding>=writes.size()||g.push_index>=push.buf_offsets.size())return original;
        const auto& w=writes[g.binding];
        if(w.dstBinding!=g.binding||w.dstArrayElement||w.descriptorCount!=1||w.pNext||
           w.descriptorType!=vk::DescriptorType::eStorageBuffer||!w.pBufferInfo)
            return original;
        const auto& b=*w.pBufferInfo;
        if(!Ub2Matrix::SafeRange(bool(b.buffer),true,b.offset,b.range,push.buf_offsets[g.push_index]))return original;
    }
    return *alternate;
}

GraphicsPipeline::~GraphicsPipeline() = default;

template <typename Attribute, typename Binding>
void GraphicsPipeline::GetVertexInputs(
    VertexInputs<Attribute>& attributes, VertexInputs<Binding>& bindings,
    VertexInputs<vk::VertexInputBindingDivisorDescriptionEXT>& divisors,
    VertexInputs<AmdGpu::Buffer>& guest_buffers, u32 step_rate_0, u32 step_rate_1) const {
    using InstanceIdType = Shader::Gcn::VertexAttribute::InstanceIdType;
    if (!fetch_shader || fetch_shader->attributes.empty()) {
        return;
    }
    const auto& vs_info = GetStage(Shader::SwStage::Vertex);
    for (const auto& attrib : fetch_shader->attributes) {
        const auto step_rate = attrib.GetStepRate();
        const auto buffer = attrib.GetSharp(vs_info);
        attributes.push_back(Attribute{
            .location = attrib.semantic,
            .binding = attrib.semantic,
            .format = LiverpoolToVK::SurfaceFormat(buffer.GetDataFmt(), buffer.GetNumberFmt()),
            .offset = 0,
        });
        bindings.push_back(Binding{
            .binding = attrib.semantic,
            .stride = buffer.GetStride(),
            .inputRate = step_rate == InstanceIdType::None ? vk::VertexInputRate::eVertex
                                                           : vk::VertexInputRate::eInstance,
        });
        const u32 divisor = step_rate == InstanceIdType::OverStepRate0
                                ? step_rate_0
                                : (step_rate == InstanceIdType::OverStepRate1 ? step_rate_1 : 1);
        if constexpr (std::is_same_v<Binding, vk::VertexInputBindingDescription2EXT>) {
            bindings.back().divisor = divisor;
        } else if (step_rate != InstanceIdType::None) {
            divisors.push_back(vk::VertexInputBindingDivisorDescriptionEXT{
                .binding = attrib.semantic,
                .divisor = divisor,
            });
        }
        guest_buffers.emplace_back(buffer);
    }
}

// Declare templated GetVertexInputs for necessary types.
template void GraphicsPipeline::GetVertexInputs(
    VertexInputs<vk::VertexInputAttributeDescription>& attributes,
    VertexInputs<vk::VertexInputBindingDescription>& bindings,
    VertexInputs<vk::VertexInputBindingDivisorDescriptionEXT>& divisors,
    VertexInputs<AmdGpu::Buffer>& guest_buffers, u32 step_rate_0, u32 step_rate_1) const;
template void GraphicsPipeline::GetVertexInputs(
    VertexInputs<vk::VertexInputAttributeDescription2EXT>& attributes,
    VertexInputs<vk::VertexInputBindingDescription2EXT>& bindings,
    VertexInputs<vk::VertexInputBindingDivisorDescriptionEXT>& divisors,
    VertexInputs<AmdGpu::Buffer>& guest_buffers, u32 step_rate_0, u32 step_rate_1) const;

boost::container::small_vector<vk::DescriptorSetLayoutBinding, 32>
GraphicsPipeline::BuildDescSetLayout() {
    boost::container::small_vector<vk::DescriptorSetLayoutBinding, 32> bindings;
    u32 binding{};

    for (const auto* stage : stages) {
        if (!stage) {
            continue;
        }
        const auto stage_bit = LogicalStageToStageBit[u32(stage->sw_stage)];
        const auto uniform_mask = UniformBufferMask(stage->sw_stage);
        for (size_t i = 0; i < stage->buffers.size(); ++i) {
            const bool uniform = i < 16 && ((uniform_mask >> i) & 1);
            bindings.push_back({
                .binding = binding++,
                .descriptorType = uniform ? vk::DescriptorType::eUniformBuffer
                                          : vk::DescriptorType::eStorageBuffer,
                .descriptorCount = 1,
                .stageFlags = stage_bit,
            });
        }
        for (const auto& image : stage->images) {
            const u32 num_bindings = image.NumBindings(*stage);
            bindings.push_back({
                .binding = binding,
                .descriptorType = image.is_written ? vk::DescriptorType::eStorageImage
                                                   : vk::DescriptorType::eSampledImage,
                .descriptorCount = num_bindings,
                .stageFlags = stage_bit,
            });
            binding += num_bindings;
        }
        for (const auto& sampler : stage->samplers) {
            bindings.push_back({
                .binding = binding++,
                .descriptorType = vk::DescriptorType::eSampler,
                .descriptorCount = 1,
                .stageFlags = stage_bit,
            });
        }
    }
    uses_push_descriptors = binding < instance.MaxPushDescriptors();
    const auto flags = uses_push_descriptors
                           ? vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR
                           : vk::DescriptorSetLayoutCreateFlagBits{};
    const vk::DescriptorSetLayoutCreateInfo desc_layout_ci = {
        .flags = flags,
        .bindingCount = static_cast<u32>(bindings.size()),
        .pBindings = bindings.data(),
    };
    auto [layout_result, layout] =
        instance.GetDevice().createDescriptorSetLayoutUnique(desc_layout_ci);
    ASSERT_MSG(layout_result == vk::Result::eSuccess,
               "Failed to create graphics descriptor set layout: {}", vk::to_string(layout_result));
    desc_layout = std::move(layout);
    return bindings;
}

} // namespace Vulkan
