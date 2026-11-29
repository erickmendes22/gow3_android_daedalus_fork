// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include "video_core/renderer_vulkan/ub2_descriptor_payload.h"

namespace Vulkan::Ub2ResourceMemo {
constexpr std::uint64_t FullMask(std::size_t n) noexcept {
    return n >= 64 ? ~std::uint64_t{0} : ((std::uint64_t{1} << n) - 1);
}
struct Changes { bool descriptors; bool constants; std::uint64_t dirty_mask; };
// One complete push set and push-constant snapshot for the current command
// buffer. Layout identity is mandatory, and unknown commands invalidate it.
// No image, buffer, synchronization or guest-memory tracking is skipped.
template<class Layout>
class State {
public:
    static constexpr std::size_t MaxPushBytes = 128;
    void Invalidate() noexcept { valid=false; }
    [[nodiscard]] Changes Update(Layout next, std::span<const void* const> sources,
                                 std::span<const std::byte> push) {
        if (sources.empty() || sources.size()>slots.size() || push.size()>constants.size()) {
            Invalidate();
            return {true,true,FullMask(sources.size())};
        }
        for (auto* source:sources) {
            if (!source) { Invalidate(); return {true,true,FullMask(sources.size())}; }
        }
        const bool same_layout=valid && layout==next;
        // Compare every slot, not just the first mismatch. The mask is valid
        // only for the exact same layout in this command-buffer epoch.
        std::uint64_t dirty=0;
        const bool full=!same_layout || count!=sources.size();
        for (std::size_t i=0;i<sources.size();++i) {
            if (full || std::memcmp(slots[i].data,sources[i],sizeof(slots[i]))!=0) {
                dirty |= std::uint64_t{1} << i;
                std::memcpy(slots[i].data,sources[i],sizeof(slots[i]));
            }
        }
        const bool push_changed=!same_layout || push_size!=push.size() ||
            std::memcmp(constants.data(),push.data(),push.size())!=0;
        if (push_changed) std::memcpy(constants.data(),push.data(),push.size());
        layout=next; count=sources.size(); push_size=push.size(); valid=true;
        return {dirty!=0,push_changed,dirty};
    }
    [[nodiscard]] std::span<const Ub2DescriptorPayload::Slot> Slots() const noexcept {
        return {slots.data(),count};
    }
private:
    Layout layout{};
    bool valid=false;
    std::size_t count=0,push_size=0;
    std::array<Ub2DescriptorPayload::Slot,Ub2DescriptorPayload::MaxBindings> slots{};
    std::array<std::byte,MaxPushBytes> constants{};
};
} // namespace Vulkan::Ub2ResourceMemo
