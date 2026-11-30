#include <assert.h>
#include <stdio.h>
#include "pacing.h"

static void simulate(unsigned hz,unsigned target,unsigned buffers) {
    Gow3Pacing p={.target=target,.display=hz};
    // For each rendered frame, simulate a compositor completion once per
    // physical refresh. A displayed buffer and an in-flight buffer remain
    // owned by the compositor. Unseen frames must be returned immediately.
    unsigned displayed=0,free_buffers=buffers;
    uint64_t epoch=0;
    for (unsigned tick=0;tick<target*5;tick++) {
        if (p.pending && tick*hz/target != (tick-1)*hz/target) {
            gow3_pacing_complete(&p,epoch);
            if (displayed) free_buffers++;
            displayed=1;
        }
        assert(free_buffers>0);
        free_buffers--;
        p.received++;
        if (gow3_pacing_drop(&p,buffers)) {
            p.discarded++;
            free_buffers++; // original acquire fence is the release
        } else {
            epoch=gow3_pacing_submit(&p);
        }
        assert(p.pending<=1);
        assert(free_buffers>0);
    }
    assert(p.received==target*5);
    assert(p.submitted+p.discarded==p.received);
    assert(p.discarded>0);
    assert(p.peak==1);
    printf("target=%u display=%u buffers=%u received=%llu submitted=%llu unseen=%llu\n",target,hz,buffers,(unsigned long long)p.received,(unsigned long long)p.submitted,(unsigned long long)p.discarded);
    gow3_pacing_reset(&p);
    uint64_t current=gow3_pacing_submit(&p);
    gow3_pacing_complete(&p,epoch); // stale callback cannot retire the new surface
    assert(p.pending==1);
    gow3_pacing_complete(&p,current);
    assert(p.pending==0);
}
int main(void) {
    simulate(60,240,3);
    simulate(60,120,3);
    simulate(90,240,4);
    simulate(120,240,3);
    Gow3Pacing p={.target=60,.display=60,.pending=1};
    assert(!gow3_pacing_drop(&p,3)); // no policy change at matching refresh
    p.target=240;
    assert(gow3_pacing_drop(&p,3));
    assert(!gow3_pacing_drop(&p,2)); // no spare buffer in a two-buffer set
    p.display=240;
    assert(!gow3_pacing_drop(&p,3));
    return 0;
}
