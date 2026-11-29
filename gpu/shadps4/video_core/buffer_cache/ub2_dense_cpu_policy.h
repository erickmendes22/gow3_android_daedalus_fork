// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace VideoCore::Ub2DenseCpu {
// A hit is valid only for the same arena, allocation epoch and submission tick.
// Retirement explicitly forgets the pointer. Collisions only lose optimization.
class TouchMemo {
    struct Stamp {
        const void* arena{};
        std::uint64_t epoch{}, tick{};
    };
    std::array<Stamp, 4> stamps{};
    Stamp& Slot(const void* arena) noexcept {
        return stamps[(reinterpret_cast<std::uintptr_t>(arena) >> 4) & 3];
    }
public:
    bool ShouldTouch(const void* arena, std::uint64_t epoch, std::uint64_t tick) noexcept {
        auto& s = Slot(arena);
        if (s.arena == arena && s.epoch == epoch && s.tick == tick) return false;
        s = {arena, epoch, tick};
        return true;
    }
    void Forget(const void* arena) noexcept {
        auto& s = Slot(arena);
        if (s.arena == arena) s = {};
    }
};
} // namespace VideoCore::Ub2DenseCpu
