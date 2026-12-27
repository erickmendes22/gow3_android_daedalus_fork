// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include "video_core/texture_cache/gow62_sampler.h"
#include "gow3_settings.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/texture_cache/sampler.h"

namespace VideoCore {

Sampler::Sampler(const Vulkan::Instance& instance, const AmdGpu::Sampler& sampler,
                 const AmdGpu::BorderColorBuffer border_color_base, const bool is_depth, float extra_lod_bias) {
    using namespace Vulkan;
    const bool game_anisotropy = AmdGpu::IsAnisoFilter(sampler.xy_mag_filter) ||
                                 AmdGpu::IsAnisoFilter(sampler.xy_min_filter);
    const int forced = Gow3Settings::Get().startup_anisotropy;
    const bool force_anisotropy = forced > 1 && !is_depth &&
                                  sampler.xy_min_filter != AmdGpu::Filter::Point &&
                                  sampler.mip_filter != AmdGpu::MipFilter::None;
    const bool eligible62 = !is_depth && sampler.mip_filter != AmdGpu::MipFilter::None &&
                              sampler.xy_min_filter != AmdGpu::Filter::Point;
    static const float cap62 = Gow62::aniso_cap(std::getenv("GOW62_ANISO_CAP"));
    static const float bias62 = Gow62::mip_bias(std::getenv("GOW62_MIP_BIAS"));
    const bool anisotropy_enable =
        instance.IsAnisotropicFilteringSupported() && (game_anisotropy || force_anisotropy) &&
        !(eligible62 && cap62 == 1.0f);
    const float requested = std::max(game_anisotropy ? sampler.MaxAniso() : 1.0f,
                                     force_anisotropy ? float(forced) : 1.0f);
    const float max_anisotropy =
        anisotropy_enable ? Gow62::cap(requested, instance.MaxSamplerAnisotropy(), cap62, eligible62) : 1.0f;
    static const char* mode = std::getenv("GOW2018_SINGLE_MIP");
    // Do not stack the positive performance bias on FSR material textures.
    static const bool fsr2018 = std::getenv("GOW2018_FSR") != nullptr;
    const bool material = fsr2018 && eligible62 && extra_lod_bias < 0 &&
        sampler.MinLod() < sampler.MaxLod() && !sampler.force_unnormalized.Value() &&
        sampler.filter_mode.Value() == AmdGpu::FilterMode::Blend;
    if (fsr2018 && !material) extra_lod_bias = 0.0f;
    const bool single = !material && Gow62::single_mip(mode && std::strcmp(mode, "1") == 0,
        is_depth, anisotropy_enable, !sampler.force_unnormalized.Value(),
        sampler.filter_mode.Value() == AmdGpu::FilterMode::Blend,
        sampler.xy_min_filter.Value() == AmdGpu::Filter::Bilinear ||
        sampler.xy_min_filter.Value() == AmdGpu::Filter::AnisoLinear,
        sampler.mip_filter.Value() == AmdGpu::MipFilter::Linear, sampler.MinLod(), sampler.MaxLod());
    if (single) {
        static thread_local unsigned count = 0;
        if (++count == 1 || count % 128 == 0)
            std::fprintf(stderr, "GOW single mip samplers=%u\n", count);
    }
    const float lod62 = eligible62 && !material ? bias62 : 0.0f;
    if (eligible62 && ((max_anisotropy < requested && cap62 > 0) || lod62 > 0)) {
        static thread_local unsigned affected=0;
        if (++affected==1 || affected%128==0)
            std::fprintf(stderr,"GOW62 sampler affected=%u aniso=%.1f->%.1f mipBias=%.1f\n",
                affected,requested,max_anisotropy,lod62);
    }
    auto border_color = LiverpoolToVK::BorderColor(sampler.border_color_type);
    if (border_color == vk::BorderColor::eFloatCustomEXT &&
        !instance.IsCustomBorderColorSupported()) {
        LOG_WARNING(Render_Vulkan, "Custom border color is not supported, falling back to black");
        border_color = vk::BorderColor::eFloatOpaqueBlack;
    }

    const auto custom_color = [&]() -> std::optional<vk::SamplerCustomBorderColorCreateInfoEXT> {
        if (border_color == vk::BorderColor::eFloatCustomEXT) {
            const auto border_color_index = sampler.border_color_ptr.Value();
            const auto border_color_buffer = border_color_base.Address<std::array<float, 4>*>();
            const auto custom_border_color_array = border_color_buffer[border_color_index];

            const vk::SamplerCustomBorderColorCreateInfoEXT ret{
                .customBorderColor =
                    vk::ClearColorValue{
                        .float32 = custom_border_color_array,
                    },
                .format = vk::Format::eR32G32B32A32Sfloat,
            };
            return ret;
        } else {
            return std::nullopt;
        }
    }();

    const vk::SamplerCreateInfo sampler_ci = {
        .pNext = custom_color ? &*custom_color : nullptr,
        .magFilter = LiverpoolToVK::Filter(sampler.xy_mag_filter),
        .minFilter = LiverpoolToVK::Filter(sampler.xy_min_filter),
        .mipmapMode = single ? vk::SamplerMipmapMode::eNearest : LiverpoolToVK::MipFilter(sampler.mip_filter),
        .addressModeU = LiverpoolToVK::ClampMode(sampler.clamp_x),
        .addressModeV = LiverpoolToVK::ClampMode(sampler.clamp_y),
        .addressModeW = LiverpoolToVK::ClampMode(sampler.clamp_z),
        .mipLodBias = std::clamp(sampler.LodBias() + extra_lod_bias + lod62, -instance.MaxSamplerLodBias(),
                                 instance.MaxSamplerLodBias()),
        .anisotropyEnable = anisotropy_enable,
        .maxAnisotropy = max_anisotropy,
        // GCN compares per instruction; a plain read of a compare sampler is undefined in Vulkan.
        .compareEnable = is_depth,
        .compareOp = LiverpoolToVK::DepthCompare(sampler.depth_compare_func),
        .minLod = sampler.MinLod(),
        .maxLod = sampler.MaxLod(),
        .borderColor = border_color,
        .unnormalizedCoordinates = false, // Handled in shader due to Vulkan limitations.
    };
    auto [sampler_result, smplr] = instance.GetDevice().createSamplerUnique(sampler_ci);
    ASSERT_MSG(sampler_result == vk::Result::eSuccess, "Failed to create sampler: {}",
               vk::to_string(sampler_result));
    handle = std::move(smplr);
}

Sampler::~Sampler() = default;

} // namespace VideoCore
