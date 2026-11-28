// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/buffer_cache/ub2_static_range.h"
#include "ub2_static_memory_guard.h"
#include <array>
#include <cassert>
using namespace Ub2StaticRange;
int main() {
    constexpr u64 a=0x1000000000ULL;
    Candidate c{};
    assert(!Observe(c,a,4096,1));
    assert(!Observe(c,a,4096,1));
    assert(!Observe(c,a,4096,2));
    assert(Observe(c,a,4096,3));
    c.promoted=true;
    assert(!Observe(c,a+4096,4096,4)); // active collision
    assert(Observe(c,a,4096,4));
    c.demoted=true;
    assert(!Observe(c,a,4096,5));
    assert(!Observe(c,a,4096,300)); // retry only after a cooldown
    assert(!Observe(c,a,4096,301));
    assert(Observe(c,a,4096,302));
    assert(Eligible(a,16384) && !Eligible(a,16385));
    assert(!Eligible(GuestLimit-1024,4096));
    assert(Slot(a,4096)<SlotCount);
    Budget budget;
    assert(budget.Charge(0) && budget.allocations==0);
    for (unsigned i=0;i<MaxExtraAllocations;++i) assert(budget.Charge(16384));
    assert(!budget.Charge(16384) && budget.Charge(0));
    Budget bytes;
    assert(bytes.Charge(MaxExtraBytes));
    assert(!bytes.Charge(1));
    std::array<uint64_t,UB2_PHYS_WORDS> bitmap{};
    assert(ub2_physical_clean(bitmap.data(),65535,2));
    ub2_mark_physical(bitmap.data(),65535,2);
    assert(!ub2_physical_clean(bitmap.data(),0,1));
    assert(!ub2_physical_clean(bitmap.data(),65536,1));
    assert(ub2_physical_clean(bitmap.data(),131072,1));
    assert(!ub2_physical_clean(bitmap.data(),UB2_PHYS_LIMIT-1,2));
    assert(ub2_overlaps(5,10,9,15) && !ub2_overlaps(5,10,10,15));
}
