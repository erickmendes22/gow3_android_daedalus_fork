// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/buffer_cache/dense_arena_policy.h"
#include <array>
#include <cassert>
using namespace DenseArenaPolicy;
int main() {
    constexpr u64 GiB = 1ULL << 30;
    static_assert(PageBits(true,8*GiB,4096,16)==24);
    static_assert(PageBits(true,8*GiB,4096,64)==26);
    static_assert(PageBits(false,8*GiB,512,16)==29);
    static_assert(PageBits(false,8*GiB,4096,16)==32);
    static_assert(PageBits(false,2*GiB,4096,16)==30);
    std::array<Span,12> pages{};
    for (unsigned i=1;i<5;++i) pages[i]={1,5};
    for (unsigned i=7;i<11;++i) pages[i]={7,11};
    auto lookup=[&](u64 p){return pages[p];};
    auto merged=Expand(3,8,pages.size(),lookup);
    assert(merged.begin==1 && merged.end==11);
    auto contained=Expand(2,3,pages.size(),lookup);
    assert(contained.begin==1 && contained.end==5);
    auto hole=Expand(5,7,pages.size(),lookup);
    assert(hole.begin==5 && hole.end==7);
    assert(Expand(11,13,pages.size(),lookup).end==0);
    pages[6]={8,10};
    assert(Expand(6,7,pages.size(),lookup).end==0);
}
