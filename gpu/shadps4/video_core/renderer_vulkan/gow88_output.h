// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
namespace Gow88 {
// A full transfer replaces every pixel, including alpha. If letterboxing is
// possible the original clear and write-after-write dependency are mandatory.
template<class Region>
inline bool covers(const Region& area, uint32_t w, uint32_t h) {
    const auto& a = area.dstOffsets[0];
    const auto& b = area.dstOffsets[1];
    return w && h && a.x == 0 && a.y == 0 && a.z == 0 && b.z == 1 &&
           b.x > 0 && b.y > 0 && uint32_t(b.x) == w && uint32_t(b.y) == h;
}
template<class State, class Rectangles>
inline void boundEmpty(State& state, const Rectangles& rects) {
    if (state.num_color_attachments || state.depth_stencil_attachment.image_view ||
        state.num_layers != 1 || rects.empty()) return;
    // No attachments to clear. Preserve every pixel inside any active
    // scissor, including when the draw participates in an occlusion query.
    uint64_t width = 1, height = 1;
    for (const auto& rect : rects) {
        if (rect.offset.x < 0 || rect.offset.y < 0) return;
        width = std::max(width, uint64_t(rect.offset.x) + rect.extent.width);
        height = std::max(height, uint64_t(rect.offset.y) + rect.extent.height);
    }
    if (width < state.width) state.width = uint16_t(width);
    if (height < state.height) state.height = uint16_t(height);
}
}
