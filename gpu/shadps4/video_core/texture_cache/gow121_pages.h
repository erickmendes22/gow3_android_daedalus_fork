// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace Gow121 {
// One bit per texture registry bucket. Writers are serialized by the registry
// mutex. Only a single-word negative result can bypass the locked lookup.
class Pages {
    using Word = std::atomic<std::uint64_t>;
    static_assert(Word::is_always_lock_free);
    static constexpr std::uint64_t Count = 1ULL << 20;
    std::array<Word, Count / 64> words{};

public:
    void inserting(std::uint64_t page) noexcept {
        if (page < Count)
            words[page / 64].fetch_or(1ULL << (page % 64), std::memory_order_release);
    }

    void emptied(std::uint64_t page) noexcept {
        if (page < Count)
            words[page / 64].fetch_and(~(1ULL << (page % 64)), std::memory_order_release);
    }

    bool possible(std::uint64_t addr, std::uint64_t size) const noexcept {
        const auto page = addr >> 20;
        if (size != 8 || page >= Count || (addr & 0xfffff) > 0xffff8)
            return true;
        return (words[page / 64].load(std::memory_order_acquire) >> (page % 64)) & 1;
    }
};
} // namespace Gow121
