#include "common/arm64_disjoint_store.h"
#include "video_core/texture_cache/readback_queue.h"
#include <array>
#include <cassert>
int main() {
    using Common::Arm64DisjointStore::Decode;
    std::array<std::uint64_t,31> regs{};
    regs[1]=0x1000; regs[0]=0x1122334455667788;
    auto s=Decode(0xf9000420,regs,0,0x1008);
    assert(s && s->size==8 && s->value==regs[0]);
    assert(!Decode(0xf9000420,regs,0,0x1009));
    assert(!Decode(0xf9400420,regs,0,0x1008)); // load
    assert(!Decode(0xa9000420,regs,0,0x1000)); // pair
    assert(!Decode(0xf8008420,regs,0,0x1000)); // post-index
    auto unscaled=Decode(0xf81f8020,regs,0,0xff8);
    assert(unscaled && unscaled->size==8);
    VideoCore::ReadbackQueue<int> q;
    q.Push(0x1c00,4,9,0);
    assert(q.IsDisjointTinyStore(0x1820,8));
    assert(q.RequiredTick(0x1820,8)==9);
    assert(q.RequiredTick(0x1c00,4,true)==9);
    assert(!q.IsDisjointTinyStore(0x1c00,4));
    assert(!q.IsDisjointTinyStore(0x1fff,8));
    q.Push(0x1e00,64,10,0);
    assert(!q.IsDisjointTinyStore(0x1820,8));
    q.Retire([](auto){return true;},[](auto&){});
    assert(!q.IsDisjointTinyStore(0x1820,8));
}
