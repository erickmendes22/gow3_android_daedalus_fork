// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include "video_core/renderer_vulkan/ub2_descriptor_payload.h"

namespace Vulkan::Ub2ResourceMemo {
struct Changes { bool descriptors; bool constants; };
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
            return {true,true};
        }
        for (auto* source:sources) {
            if (!source) { Invalidate(); return {true,true}; }
        }
        const bool same_layout=valid && layout==next;
        bool desc_changed=!same_layout || count!=sources.size();
        if (!desc_changed) {
            for (std::size_t i=0;i<count;++i) {
                if (std::memcmp(slots[i].data,sources[i],sizeof(slots[i]))!=0) {
                    desc_changed=true;
                    break;
                }
            }
        }
        const bool push_changed=!same_layout || push_size!=push.size() ||
            std::memcmp(constants.data(),push.data(),push.size())!=0;
        if (desc_changed) {
            for (std::size_t i=0;i<sources.size();++i)
                std::memcpy(slots[i].data,sources[i],sizeof(slots[i]));
        }
        if (push_changed) std::memcpy(constants.data(),push.data(),push.size());
        layout=next; count=sources.size(); push_size=push.size(); valid=true;
        return {desc_changed,push_changed};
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
