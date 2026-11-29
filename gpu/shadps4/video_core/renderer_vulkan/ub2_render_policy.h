// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace Vulkan::Ub2RenderPolicy {
// Only a clear followed by a non-clearing draw with identical attachment
// identity, layouts, extent and aspects may share the existing render pass.
template<class State>
constexpr bool ContinueAfterClear(const State& old, const State& next) {
    if (old.width != next.width || old.height != next.height ||
        old.num_layers != next.num_layers ||
        old.num_color_attachments != next.num_color_attachments ||
        next.num_color_attachments > next.color_attachments.size()) return false;
    const auto& od = old.depth_stencil_attachment;
    const auto& nd = next.depth_stencil_attachment;
    bool cleared = od.depth_clear || od.stencil_clear;
    if (nd.depth_clear || nd.stencil_clear || od.image_view != nd.image_view ||
        od.image_layout != nd.image_layout || od.has_depth != nd.has_depth ||
        od.has_stencil != nd.has_stencil) return false;
    for (std::uint32_t i = 0; i < next.num_color_attachments; ++i) {
        const auto& a = old.color_attachments[i];
        const auto& b = next.color_attachments[i];
        if (b.is_clear || a.image_view != b.image_view || a.image_layout != b.image_layout)
            return false;
        cleared |= a.is_clear != 0;
    }
    return cleared;
}
constexpr bool SkipDepthStore(bool qualified, bool readonly_layout, bool attached,
                              bool depth_clear, bool stencil_clear) {
    return qualified && readonly_layout && attached && !depth_clear && !stencil_clear;
}
// Read-only execution dependencies may be retained only when every
// tracked hazard is absent. Limit the number of retained epochs.
constexpr bool RetainBufferReads(bool qualified, bool has_reads, bool has_writes,
                                  bool hazard, unsigned retained) noexcept {
    return qualified && has_reads && !has_writes && !hazard && retained < 64;
}
} // namespace Vulkan::Ub2RenderPolicy
