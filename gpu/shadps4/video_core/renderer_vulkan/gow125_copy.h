// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace Gow125 {
// The caller still registers conservative bounds after the copy. A hit on
// padding alone doesn't require consuming all pending dependencies here.
template <class Regions, class Query>
bool CopyConflict(const Regions& regions, bool hit, Query accessed) {
    if (!hit) return false;
    if (regions.size() > 16) return true;
    for (const auto& region : regions) {
        if (accessed(region)) return true;
    }
    return false;
}
} // namespace Gow125
