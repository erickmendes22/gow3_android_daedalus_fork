// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
namespace VideoCore::MaliInlineUpload {
// Conservative small-copy ceiling. Bound both memory bandwidth and VMA
// queries; never select a sparse/raw guest path or a large texture upload.
constexpr bool Eligible(bool backing_resolved, std::uint64_t bytes, std::size_t regions) {
    return backing_resolved && bytes && bytes <= 16 * 1024 && regions && regions <= 16;
}
}
