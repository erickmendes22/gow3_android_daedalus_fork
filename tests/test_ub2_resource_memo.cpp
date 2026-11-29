// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_resource_memo.h"
#include <cassert>
#include <array>
using Vulkan::Ub2ResourceMemo::State;
int main() {
    State<unsigned> memo;
    Ub2DescriptorPayload::Slot a{},b{};
    std::array<const void*,2> descriptors{&a,&b};
    std::array<std::byte,8> push{};
    auto c=memo.Update(1,descriptors,push); assert(c.descriptors&&c.constants);
    c=memo.Update(1,descriptors,push); assert(!c.descriptors&&!c.constants);
    push[2]=std::byte{1}; c=memo.Update(1,descriptors,push); assert(!c.descriptors&&c.constants);
    b.data[17]=std::byte{9}; c=memo.Update(1,descriptors,push); assert(c.descriptors&&!c.constants);
    assert(memo.Slots()[1].data[17]==std::byte{9});
    c=memo.Update(2,descriptors,push); assert(c.descriptors&&c.constants);
    memo.Invalidate(); c=memo.Update(2,descriptors,push); assert(c.descriptors&&c.constants);
    c=memo.Update(2,std::span<const void* const>{descriptors.data(),1},push);
    assert(c.descriptors&&!c.constants);
    descriptors[0]=nullptr; c=memo.Update(2,descriptors,push); assert(c.descriptors&&c.constants);
    descriptors[0]=&a; c=memo.Update(2,descriptors,push); assert(c.descriptors&&c.constants);
}
