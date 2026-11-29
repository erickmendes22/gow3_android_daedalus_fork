// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Vulkan::Ub2ResourceReuse {
// Only recycle a resource whose retirement tick is proven complete.
// Search the entire ring before making a potentially expensive driver query.
inline std::optional<std::size_t> Find(std::span<const std::uint64_t> ticks,
                                       std::size_t hint, std::uint64_t completed) {
    if (ticks.empty()) return std::nullopt;
    if (hint >= ticks.size()) hint = 0;
    for (std::size_t i = hint; i < ticks.size(); ++i)
        if (ticks[i] <= completed) return i;
    for (std::size_t i = 0; i < hint; ++i)
        if (ticks[i] <= completed) return i;
    return std::nullopt;
}

template<class Refresh>
std::optional<std::size_t> FindOrRefresh(std::span<const std::uint64_t> ticks,
    std::size_t hint, std::uint64_t completed, Refresh&& refresh) {
    if (ticks.empty()) return std::nullopt;
    if (auto found=Find(ticks,hint,completed)) return found;
    return Find(ticks,hint,refresh());
}

// A returned Vulkan timeline value already proves completion. A competing
// refresh/wait may publish a newer one; never regress the known completion tick.
inline void PublishCompletedTick(std::atomic<std::uint64_t>& known, std::uint64_t completed) {
    auto previous=known.load(std::memory_order_relaxed);
    while (previous < completed &&
           !known.compare_exchange_weak(previous,completed,std::memory_order_release,
                                        std::memory_order_relaxed)) {}
}
} // namespace Vulkan::Ub2ResourceReuse
