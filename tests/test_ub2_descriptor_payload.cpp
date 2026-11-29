// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_descriptor_payload.h"
#include <array>
#include <cassert>
using namespace Ub2DescriptorPayload;
int main() {
    static_assert(!ShouldKickCompact(24*1024-1, true, 0, true));
    static_assert(ShouldKickCompact(24*1024, true, 0, true));
    static_assert(ShouldKickCompact(32*1024-1, true, 0, true));
    static_assert(!ShouldKickCompact(32*1024, true, 0, true));
    static_assert(!ShouldKickCompact(24*1024, false, 0, true));
    static_assert(!ShouldKickCompact(24*1024, true, 1, true));
    static_assert(!ShouldKickCompact(24*1024, true, 0, false));
    static_assert(Matches(2,7,2,7,1,0,false));
    static_assert(!Matches(2,7,3,7,1,0,false));
    static_assert(!Matches(2,7,2,8,1,0,false));
    static_assert(!Matches(2,7,2,7,2,0,false));
    static_assert(!Matches(2,7,2,7,1,1,false));
    static_assert(!Matches(2,7,2,7,1,0,true));
    std::array<Slot,MaxBindings> data;
    struct Info { std::uint64_t handle,offset,range; };
    for (std::size_t i=0;i<data.size();++i) {
        const Info in{0x1111111111ULL+i,i*4096,16384};
        assert(Copy(data[i],&in));
    }
    for (std::size_t i=0;i<data.size();++i) {
        Info out{};
        std::memcpy(&out,data[i].data,sizeof(out));
        assert(out.handle==0x1111111111ULL+i && out.offset==i*4096 && out.range==16384);
    }
    assert(!Copy(data[0],static_cast<const Info*>(nullptr)));
}
