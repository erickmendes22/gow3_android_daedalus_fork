// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace Vulkan::Ub2CpuBindingMemo {
// Producer-side cache. Every unknown command and each new command buffer
// invalidate both the pipeline handle and all externally tracked vertex state.
template<class Handle>
class State {
public:
    [[nodiscard]] std::uint64_t Epoch() const noexcept { return epoch; }
    void Invalidate() noexcept { current = Handle{}; ++epoch; }
    [[nodiscard]] bool Change(Handle next) noexcept {
        if (current == next && next != Handle{}) return false;
        current = next;
        return true;
    }
private:
    std::uint64_t epoch = 1;
    Handle current{};
};
}
