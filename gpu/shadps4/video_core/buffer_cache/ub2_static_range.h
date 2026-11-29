// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstddef>

namespace Ub2StaticRange {
using u64 = std::uint64_t;
using u32 = std::uint32_t;
constexpr unsigned SlotBits = 15;
constexpr std::size_t SlotCount = 1u << SlotBits;
constexpr u64 WindowShift = 16;
constexpr u64 GuestLimit = u64{1} << 40;
constexpr u64 MaxExtraBytes = u64{64} << 20;
constexpr unsigned MaxExtraAllocations = 128;
constexpr std::size_t MaxTrackedPages = 16384;

struct Candidate {
    u64 address{}, last_tick{}, generation{}, physical{};
    u32 size{};
    unsigned visits{};
    bool promoted{}, demoted{};
};
constexpr std::size_t Slot(u64 address, u32 size) {
    return ((address ^ (u64{size} << 40)) * 0x9e3779b97f4a7c15ULL) >> (64 - SlotBits);
}
constexpr bool Eligible(u64 address, u32 size, bool small=false) {
    return (size>=1024 || (small && size>=64 && (address&3)==0)) &&
           size <= 16384 && address && address < GuestLimit &&
           size <= GuestLimit - address;
}
// Never treat repeated bindings in a single submission as proof of stability.
// Retain a live promoted entry on collisions; do not evict an active range.
constexpr bool Observe(Candidate& c, u64 address, u32 size, u64 tick) {
    const bool same = c.address == address && c.size == size;
    if (!same || (c.demoted && tick - c.last_tick > 256)) {
        if (!same && c.promoted && !c.demoted && tick - c.last_tick < 256) return false;
        c = {.address = address, .size = size};
    }
    if (c.demoted) {
        // Continuous dynamic bindings must not be re-promoted periodically.
        // Only a real idle interval permits another trial.
        c.last_tick = tick;
        return false;
    }
    // Frequently rewritten small constants must survive eight distinct
    // submissions before attempting the existing physical/page certification.
    const unsigned threshold=size<1024 ? 8 : 3;
    if (!c.visits || c.last_tick != tick) {
        if (c.visits < threshold) ++c.visits;
        c.last_tick = tick;
    }
    return c.visits >= threshold;
}
struct Budget {
    u64 bytes{};
    unsigned allocations{};
    constexpr bool Charge(u64 missing) {
        if (!missing) return true;
        if (allocations >= MaxExtraAllocations || missing > MaxExtraBytes - bytes) return false;
        bytes += missing;
        ++allocations;
        return true;
    }
};
} // namespace Ub2StaticRange
