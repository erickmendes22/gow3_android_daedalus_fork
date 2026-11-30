// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace Common::MaliDisjointPolicy {
enum class Decision { NoTiny, Conflict, Unwatched, InvalidRange, Allow };
// A pending image is only an exact byte dependency if the full store
// intersects it. Still require a tiny watched entry to scope this policy.
template<class Entries>
Decision Classify(const Entries& entries, std::uint64_t address, std::uint64_t size) {
    if (!size || size > 32 || address > UINT64_MAX - size ||
        (address & 4095) + size > 4096) return Decision::InvalidRange;
    bool tiny = false;
    for (const auto& e : entries) {
        if (!e.valid || !e.size) continue;
        if (e.address > UINT64_MAX - e.size || e.address + e.size > UINT64_MAX - 4095) return Decision::Conflict;
        const auto start = e.address & ~std::uint64_t{4095};
        const auto end = (e.address + e.size + 4095) & ~std::uint64_t{4095};
        if (address >= end || start >= address + size) continue;
        if (address < e.address + e.size && e.address < address + size) return Decision::Conflict;
        if (!e.watched) return Decision::Unwatched;
        tiny |= e.size <= 4;
    }
    return tiny ? Decision::Allow : Decision::NoTiny;
}
} // namespace Common::MaliDisjointPolicy
