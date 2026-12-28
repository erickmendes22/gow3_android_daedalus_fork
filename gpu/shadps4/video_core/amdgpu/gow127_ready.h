// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <bit>
#include <cstdint>

namespace AmdGpu {
// Enqueue and final removal for the same queue must hold its mutex.
// Only the command processor removes tasks or advances the cursor.
class ReadyQueues127 {
    std::atomic<std::uint64_t> bits{};
public:
    void Publish(unsigned id) {
        bits.fetch_or(std::uint64_t{1} << id, std::memory_order_release);
    }
    void Retire(unsigned id) {
        bits.fetch_and(~(std::uint64_t{1} << id), std::memory_order_release);
    }
    bool Only(unsigned id) const {
        return bits.load(std::memory_order_acquire) == (std::uint64_t{1} << id);
    }
    int Next(int previous) const {
        const auto ready = bits.load(std::memory_order_acquire);
        if (!ready) return -1;
        const auto later = ready & (~std::uint64_t{0} << (previous + 1));
        return std::countr_zero(later ? later : ready);
    }
};
} // namespace AmdGpu
