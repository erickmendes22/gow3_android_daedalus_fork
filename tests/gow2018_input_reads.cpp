// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdio>
#include "video_core/renderer_vulkan/vk_barrier_tracker.h"
using namespace Vulkan;
int main() {
    BarrierTracker tracker;
    // Exercise 37 indirect dispatches, draw args/counts and streamed inputs.
    for (unsigned frame=0;frame<1000;frame++) {
        const u64 base=(u64(frame)<<26)+4088;
        const u64 sizes[]={12,16,20,4,4096,8192};
        for (unsigned i=0;i<37;i++) {
            const u64 start=base+i*16384, size=sizes[i%6];
            const AddressRange r{0x41000000,start,start+size-1};
            tracker.InsertRange(r,Access::Write);
            assert(tracker.FindRange(r,Access::Write));
            tracker.Clear();
            assert(!tracker.FindRange(r,Access::Write));
            tracker.InsertRange(r,Access::Read);
            const auto end=r.range_end;
            assert(tracker.FindRange({r.resource,end,end+7},Access::Read));
            assert(tracker.FindRange({r.resource,start-1,start},Access::Read));
            assert(!tracker.FindRange({r.resource,end+1,end+8},Access::Read));
            assert(!tracker.FindRange({r.resource+8,start,end},Access::Read));
            tracker.Clear();
            assert(!tracker.FindRange(r,Access::Read));
        }
    }
    puts("PASS: 37000 input read/write transitions");
}
