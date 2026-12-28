// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

namespace Gow124 {
// Only for staging -> arena after host tasks have captured their own spans.
// Never merge guest reads, cross a hole, reorder or expand the copied bytes.
template<class Copies>
void Compact(Copies& copies) {
    if (copies.size() < 2) return;
    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    std::size_t out = 0;
    for (std::size_t i = 1; i < copies.size(); ++i) {
        auto& prev = copies[out];
        const auto& next = copies[i];
        if (prev.size && next.size && prev.size <= limit - next.size &&
            next.srcOffset >= prev.srcOffset && next.srcOffset - prev.srcOffset == prev.size &&
            next.dstOffset >= prev.dstOffset && next.dstOffset - prev.dstOffset == prev.size) {
            prev.size += next.size;
        } else {
            ++out;
            if (out != i) copies[out] = next;
        }
    }
    if (out + 1 < copies.size()) copies.resize(out + 1);
}
} // namespace Gow124
