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
    regs[2] = 8;
    auto indexed=Decode(0xf8226820,regs,0,0x1008);
    assert(indexed && indexed->size==8 && indexed->value==regs[0]);
    regs[2] = 1;
    assert(Decode(0xf8227820,regs,0,0x1008));
    assert(Decode(0xf8225820,regs,0,0x1008));
    assert(!Decode(0xf8626820,regs,0,0x1001)); // load
    regs[2] = 0xfffffff8u;
    assert(Decode(0xb822c820,regs,0,0xff8)); // SXTW
    using Common::Arm64DisjointStore::DecodeVector;
    auto qstore=DecodeVector(0x3d800420,regs,0,0x1010,17,29);
    assert(qstore && qstore->size==16 && qstore->value==17 && qstore->high==29);
    assert(DecodeVector(0x3c9f0020,regs,0,0xff0,17,29));
    regs[2]=1;
    assert(DecodeVector(0x3ca27820,regs,0,0x1010,17,29));
    assert(DecodeVector(0xfd000420,regs,0,0x1008,17,29)->size==8);
    assert(DecodeVector(0xbd000420,regs,0,0x1004,17,29)->size==4);
    assert(!DecodeVector(0x3dc00420,regs,0,0x1010,17,29)); // load
    assert(!DecodeVector(0x3c810c20,regs,0,0x1010,17,29)); // writeback
    assert(!DecodeVector(0xad010820,regs,0,0x1020,17,29)); // pair
    assert(!DecodeVector(0x3d800420,regs,0,0x1018,17,29));
    VideoCore::ReadbackQueue<int> q;
    q.Push(0x1c00,4,9,0);
    assert(q.IsDisjointTinyStore(0x1820,8));
    assert(q.IsDisjointTinyStore(0x1820,16));
    assert(!q.IsDisjointTinyStore(0x1bf8,16));
    assert(!q.IsDisjointTinyStore(0x1ff8,16));
    assert(!q.RequiredTick(0x1820,16,true));
    assert(q.RequiredTick(0x1820,8)==9);
    assert(q.RequiredTick(0x1c00,4,true)==9);
    assert(!q.IsDisjointTinyStore(0x1c00,4));
    assert(!q.IsDisjointTinyStore(0x1fff,8));
    q.Push(0x1e00,64,10,0);
    assert(!q.IsDisjointTinyStore(0x1820,8));
    q.Retire([](auto){return true;},[](auto&){});
    assert(!q.IsDisjointTinyStore(0x1820,8));
}
