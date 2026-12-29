/* CPU-only regression for the R3 PRT fault. Offsets relative to the
 * original aperture at 0x5000000000. No game files required. */
#include "../src/runtime_memory.c"
#include <assert.h>
static const struct { uintptr_t offset; size_t size; } requests[]={
    {0x3dfa800000ULL,262144},
    {0x3dfa840000ULL,262144},
    {0x3dfa880000ULL,262144},
    {0x3dfa8c0000ULL,262144},
    {0x3dfa900000ULL,262144},
    {0x3dfa940000ULL,262144},
    {0x3dfa980000ULL,262144},
    {0x3dfa9c0000ULL,262144},
    {0x3dfaa00000ULL,262144},
    {0x3dfaa40000ULL,262144},
    {0x3dfaa80000ULL,180224},
    {0x3e06800000ULL,180224},
    {0x3e08000000ULL,180224},
    {0x3e0e000000ULL,98304},
    {0x3e0f800000ULL,98304},
    {0x3e11000000ULL,180224},
    {0x3e12800000ULL,180224},
    {0x3e20000000ULL,98304},
    {0x3e21800000ULL,98304},
    {0x3e23000000ULL,262144},
    {0x3e23040000ULL,98304},
    {0x3e26000000ULL,98304},
    {0x3e27800000ULL,98304},
    {0x3e29000000ULL,98304},
    {0x3e2a800000ULL,180224},
    {0x3e2c000000ULL,262144},
    {0x3e2c040000ULL,98304},
    {0x3e2f000000ULL,98304},
};
static const struct { uintptr_t offset; size_t size; } r63_requests[]={
    {0x21bc880000ULL,180224},
    {0x21be140000ULL,98304},
    {0x21bf880000ULL,180224},
    {0x21c1080000ULL,180224},
    {0x21d1800000ULL,180224},
    {0x21e2000000ULL,262144},
    {0x21e2040000ULL,98304},
    {0x21ec800000ULL,262144},
    {0x21ec840000ULL,262144},
    {0x21ec880000ULL,262144},
    {0x21f1000000ULL,262144},
    {0x21f1040000ULL,262144},
    {0x21f1080000ULL,262144},
    {0x21f4000000ULL,262144},
    {0x21f4040000ULL,262144},
    {0x21f4080000ULL,262144},
    {0x221e540000ULL,98304},
    {0x2222800000ULL,180224},
    {0x224f800000ULL,262144},
    {0x224f840000ULL,262144},
    {0x224f880000ULL,262144},
    {0x2255800000ULL,98304},
    {0x2278000000ULL,180224},
    {0x227f800000ULL,180224},
    {0x2282880000ULL,180224},
    {0x2290080000ULL,180224},
    {0x2291880000ULL,180224},
    {0x2293100000ULL,262144},
    {0x2293140000ULL,98304},
    {0x2294880000ULL,180224},
    {0x2296100000ULL,262144},
    {0x2296140000ULL,98304},
    {0x22c7880000ULL,180224},
    {0x22c9140000ULL,98304},
    {0x22ca880000ULL,180224},
    {0x22cc080000ULL,180224},
    {0x22e2a80000ULL,180224},
    {0x22e4080000ULL,180224},
    {0x22e5880000ULL,180224},
    {0x22e7080000ULL,180224},
    {0x22e8a80000ULL,180224},
    {0x22f0000000ULL,262144},
    {0x22f0040000ULL,98304},
    {0x22f1800000ULL,262144},
    {0x22f1840000ULL,98304},
    {0x22f3000000ULL,180224},
    {0x2302000000ULL,180224},
    {0x2311540000ULL,98304},
    {0x2312d40000ULL,98304},
    {0x234ea80000ULL,180224},
    {0x2350540000ULL,98304},
    {0x2351d40000ULL,98304},
    {0x2353280000ULL,180224},
    {0x2354940000ULL,98304},
    {0x2357d40000ULL,98304},
    {0x235f000000ULL,262144},
    {0x235f040000ULL,262144},
    {0x235f080000ULL,180224},
    {0x2360800000ULL,262144},
    {0x2360840000ULL,262144},
    {0x2360880000ULL,262144},
    {0x23608c0000ULL,262144},
    {0x2360900000ULL,262144},
    {0x2360940000ULL,98304},
    {0x2363880000ULL,180224},
    {0x238c000000ULL,262144},
    {0x238c040000ULL,98304},
    {0x238d940000ULL,98304},
    {0x2392140000ULL,98304},
    {0x2393900000ULL,262144},
    {0x2393940000ULL,98304},
    {0x23b9000000ULL,262144},
    {0x23b9040000ULL,262144},
    {0x23b9080000ULL,262144},
    {0x23b90c0000ULL,262144},
    {0x23b9100000ULL,262144},
    {0x23b9140000ULL,98304},
    {0x23ba800000ULL,262144},
    {0x23ba840000ULL,262144},
    {0x23ba880000ULL,262144},
    {0x23ba8c0000ULL,262144},
    {0x23ba900000ULL,262144},
    {0x23ba940000ULL,262144},
    {0x23ba980000ULL,262144},
    {0x23ba9c0000ULL,262144},
    {0x23baa00000ULL,262144},
    {0x23baa40000ULL,262144},
    {0x23baa80000ULL,262144},
    {0x23baac0000ULL,262144},
    {0x23bab00000ULL,262144},
    {0x23bab40000ULL,262144},
    {0x23bab80000ULL,262144},
    {0x23babc0000ULL,262144},
    {0x23bac00000ULL,262144},
    {0x23bac40000ULL,262144},
    {0x23bac80000ULL,262144},
    {0x23bacc0000ULL,262144},
    {0x23bad00000ULL,262144},
    {0x23bad40000ULL,98304},
    {0x23bc000000ULL,262144},
    {0x23bc040000ULL,262144},
    {0x23bc080000ULL,262144},
    {0x23bc0c0000ULL,262144},
    {0x23bc100000ULL,262144},
    {0x23bc140000ULL,262144},
    {0x23bc180000ULL,262144},
    {0x23bc1c0000ULL,262144},
    {0x23bc200000ULL,262144},
    {0x23bc240000ULL,262144},
    {0x23bc280000ULL,262144},
    {0x23bc2c0000ULL,262144},
    {0x23bc300000ULL,262144},
    {0x23bc340000ULL,262144},
    {0x23bc380000ULL,262144},
    {0x23bc3c0000ULL,262144},
    {0x23bc400000ULL,262144},
    {0x23bc440000ULL,262144},
    {0x23bc480000ULL,262144},
    {0x23bc4c0000ULL,262144},
    {0x23bc500000ULL,262144},
    {0x23bc540000ULL,98304},
    {0x23bd800000ULL,262144},
    {0x23bd840000ULL,262144},
    {0x23bd880000ULL,262144},
    {0x23bd8c0000ULL,262144},
    {0x23bd900000ULL,262144},
    {0x23bd940000ULL,262144},
    {0x23bd980000ULL,262144},
    {0x23bd9c0000ULL,262144},
    {0x23bda00000ULL,262144},
    {0x23bda40000ULL,262144},
    {0x23bda80000ULL,180224},
    {0x23bf000000ULL,262144},
    {0x23bf040000ULL,262144},
    {0x23bf080000ULL,262144},
    {0x23bf0c0000ULL,262144},
    {0x23bf100000ULL,262144},
    {0x23bf140000ULL,262144},
    {0x23bf180000ULL,262144},
    {0x23bf1c0000ULL,262144},
    {0x23bf200000ULL,262144},
    {0x23bf240000ULL,262144},
    {0x23bf280000ULL,180224},
    {0x23c0a80000ULL,180224},
    {0x23c3800000ULL,180224},
    {0x23c5000000ULL,262144},
    {0x23c5040000ULL,262144},
    {0x23c5080000ULL,262144},
    {0x23c6800000ULL,262144},
    {0x23c6840000ULL,262144},
    {0x23c6880000ULL,262144},
    {0x23c8000000ULL,262144},
    {0x23c8040000ULL,262144},
    {0x23c8080000ULL,262144},
    {0x23dd280000ULL,180224},
    {0x23ded40000ULL,98304},
    {0x2422000000ULL,180224},
    {0x2423800000ULL,98304},
    {0x2425000000ULL,98304},
    {0x2426880000ULL,180224},
    {0x2431280000ULL,180224},
    {0x2432a80000ULL,180224},
    {0x2434540000ULL,98304},
    {0x2435d40000ULL,98304},
    {0x2456840000ULL,98304},
    {0x2470080000ULL,180224},
    {0x2471900000ULL,262144},
    {0x2471940000ULL,98304},
    {0x2473280000ULL,180224},
    {0x2474d00000ULL,262144},
    {0x2474d40000ULL,98304},
    {0x2476000000ULL,262144},
    {0x2476040000ULL,98304},
    {0x24a1800000ULL,180224},
    {0x24b5280000ULL,180224},
    {0x24bc940000ULL,98304},
    {0x24c1140000ULL,98304},
    {0x24df540000ULL,98304},
    {0x24ec800000ULL,98304},
    {0x24ee140000ULL,98304},
    {0x2506040000ULL,98304},
    {0x2507800000ULL,98304},
    {0x2509040000ULL,98304},
    {0x250a800000ULL,98304},
    {0x2527000000ULL,262144},
    {0x2527040000ULL,262144},
    {0x2527080000ULL,262144},
    {0x252a000000ULL,262144},
    {0x252a040000ULL,98304},
    {0x252e840000ULL,98304},
    {0x2530000000ULL,262144},
    {0x2530040000ULL,262144},
    {0x2530080000ULL,262144},
    {0x25300c0000ULL,262144},
    {0x2530100000ULL,262144},
    {0x2530140000ULL,262144},
    {0x2530180000ULL,262144},
    {0x25301c0000ULL,262144},
    {0x2530200000ULL,262144},
    {0x2530240000ULL,262144},
    {0x2530280000ULL,262144},
    {0x25302c0000ULL,262144},
    {0x2530300000ULL,262144},
    {0x2530340000ULL,262144},
    {0x2530380000ULL,262144},
    {0x25303c0000ULL,262144},
    {0x2530400000ULL,262144},
    {0x2530440000ULL,262144},
    {0x2530480000ULL,262144},
    {0x25304c0000ULL,262144},
    {0x2530500000ULL,262144},
    {0x2530540000ULL,98304},
    {0x253a800000ULL,180224},
    {0x2597940000ULL,98304},
    {0x25a6d40000ULL,98304},
    {0x25b1000000ULL,98304},
    {0x25b2800000ULL,180224},
    {0x25be800000ULL,180224},
    {0x25c6080000ULL,180224},
    {0x25c7840000ULL,98304},
    {0x25c9140000ULL,98304},
    // R65 log: rejected because the exclusive guard ended at this tile's
    // starting address (+0x4210000000).
    {0x4210000000ULL,262144},
};
int main(void) {
    void *base=(void*)USER_MIN, *arena=(void*)0x1040000000ULL;
    assert(!reserve_range(&arena,1ULL<<36,MAP_FIXED_FLAG,PAGE));
    // Reproduce the R16 host collision. The old temporary probe missed it.
    void *busy=(void*)0x5918800000ULL;
    assert(mmap(busy,180224,PROT_READ|PROT_WRITE,
                MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==busy);
    *(int*)busy=163;
    runtime_memory_reserve();
    // No layout can own the complete interval while this page is live.
    assert(!runtime_memory_prt_ready() && *(int*)busy==163);
    assert(!munmap(busy,180224));
    // A failed stream reservation releases the boot page. Conversely a
    // busy boot page rejects the layout without displacing its owner.
    void *fixed=(void*)GOW_FIXED_START;
    const int anon=MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE;
    assert(mmap(fixed,65536,PROT_READ|PROT_WRITE,anon,-1,0)==fixed);
    memset(fixed,0x5c,65536);
    runtime_memory_reserve();
    assert(!runtime_memory_prt_ready());
    assert(((unsigned char*)fixed)[65535]==0x5c);
    assert(!munmap(fixed,65536));
    // A sparse host page outside the active span must still survive.
    busy=(void*)0x3e00000000ULL;
    assert(mmap(busy,180224,PROT_READ|PROT_WRITE,
                MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==busy);
    *(int*)busy=163;
    runtime_memory_reserve();
    assert(early_base && early_lo<=GOW_PRT_REQUIRED_LO && early_hi>=GOW_PRT_REQUIRED_HI);
    assert(!full_prt_window(0x2000004000ULL, GOW_PRT_REQUIRED_HI));
    assert(!full_prt_window(GOW_PRT_REQUIRED_LO, GOW_PRT_REQUIRED_HI-16384));
    assert(!full_prt_window(0x21b0000000ULL, GOW_PRT_REQUIRED_HI));
    assert(early_lo<=0x1100000000ULL);
    assert(runtime_memory_prt_ready());
    // Reproduce the interval between early reservation and guest mapping.
    assert(mmap(fixed,65536,PROT_NONE,anon,-1,0)==MAP_FAILED && errno==EEXIST);
    void *gap=(char*)fixed+65536;
    assert(mmap(gap,PAGE,PROT_READ|PROT_WRITE,anon,-1,0)==gap);
    *(int*)gap=17;
    uintptr_t expected=early_base;
    assert(!reserve_range(&base,GOW_PRT_SIZE,MAP_NO_OVERWRITE,PAGE));
    assert((uintptr_t)base==expected && !early_base);
    assert(!set_prt(0,base,GOW_PRT_SIZE));
    int64_t phys=0;
    assert(!direct_allocate(0,POOL_SIZE,8<<20,PAGE,0,&phys));
    assert(vmas[vma_index((uintptr_t)fixed)].phys==GOW_GUARD);
    assert(!direct_map(&fixed,65536,3,MAP_FIXED_FLAG,phys,PAGE));
    memset(fixed,0x52,65536);
    assert(!direct_unmap(fixed,65536));
    assert(mmap(fixed,65536,PROT_NONE,anon,-1,0)==MAP_FAILED && errno==EEXIST);
    assert(!direct_map(&fixed,65536,3,MAP_FIXED_FLAG,phys,PAGE));
    assert(((unsigned char*)fixed)[65535]==0x52 && *(int*)gap==17);
    assert(!munmap(gap,PAGE));
    *(int*)fixed=42;
    phys+=65536;
    // Exercise a low, a high and a tail tile in the lower stream band.
    const uintptr_t low_band[]={0x1100000000ULL,0x1400000000ULL,0x1453000000ULL,0x1642000000ULL,0x17f9940000ULL,0x17fffc0000ULL,0x1800000000ULL,0x1c80000000ULL,0x1cfffc0000ULL};
    for (unsigned k=0;k<sizeof low_band/sizeof *low_band;k++) {
        void *p=(char*)base+low_band[k];
        assert(vmas[vma_index((uintptr_t)p)].phys==GOW_GUARD);
        assert(!direct_map(&p,262144,3,MAP_FIXED_FLAG,phys,PAGE));
        memset(p,0x71,262144);
        assert(!direct_unmap(p,262144));
        assert(vmas[vma_index((uintptr_t)p)].phys==GOW_GUARD);
    }
    {
        void *collision=busy;
        assert(vmas[vma_index((uintptr_t)busy)].phys==GOW_SPARSE);
        assert(direct_map(&collision,PAGE,3,MAP_FIXED_FLAG,phys,PAGE));
        assert(*(int*)busy==163);
    }
    // R98: write and remap the faulting tile and both old gap boundaries.
    const uintptr_t former_gap[]={0x1d00000000ULL,0x1dfe000000ULL,
                                   0x1f85840000ULL,0x1ffffc0000ULL};
    for (unsigned k=0;k<sizeof former_gap/sizeof *former_gap;k++) {
        void *tile=(char*)base+former_gap[k];
        for (int pass=0;pass<2;pass++) {
            assert(vmas[vma_index((uintptr_t)tile)].phys==GOW_GUARD);
            assert(!direct_map(&tile,180224,3,MAP_FIXED_FLAG,phys,PAGE));
            memset(tile,0x75,180224);
            assert(!direct_unmap(tile,180224));
        }
    }
    // Exercise the first two streaming sizes below the former lower bound.
    const size_t low_sizes[]={180224,98304};
    for (int k=0;k<2;k++) {
        size_t len=low_sizes[k];
        void *p=(char*)base+GOW_PRT_REQUIRED_LO+k*0x200000ULL;
        assert((uintptr_t)p>=guard_start && (uintptr_t)p+len<=guard_end);
        for (int j=0;j<2;j++) {
            assert(!direct_map(&p,len,3,MAP_FIXED_FLAG,phys,PAGE));
            memset(p,0x57,len);
            assert(((unsigned char*)p)[len-1]==0x57);
            assert(!direct_unmap(p,len));
        }
    }
    BatchEntry e={.start=(char*)base+0x3818800000ULL,.length=180224,.offset=phys,.prot=3};
    int done=0;
    assert(e.start!=busy && !batch_map2(&e,1,&done,MAP_FIXED_FLAG) && done==1);
    memset(e.start,42,e.length);
    assert(*(int*)busy==163);
    assert(!direct_unmap(e.start,e.length));
    // A host allocation must not be able to steal a released tile.
    assert(runtime_memory_clamp((uintptr_t)e.start,1)==0);
    void *steal=mmap(e.start,e.length,PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    assert(steal==MAP_FAILED && errno==EEXIST);
    assert(!batch_map2(&e,1,&done,MAP_FIXED_FLAG) && done==1);
    assert(*(unsigned char*)e.start==42);
    phys+=e.length;
    assert(runtime_memory_clamp((uintptr_t)fixed,131072)==65536);
    const uintptr_t samples[]={0x26aa000000ULL,0x26fe000000ULL,0x2ff3840000ULL,0x2ffe000000ULL,0x2fff840000ULL,0x420e800000ULL,0x3104800000ULL,0x34d6800000ULL,0x35ce140000ULL,0x368c800000ULL,0x3730140000ULL,0x41dd000000ULL};
    for (size_t i=0;i<sizeof(samples)/sizeof(*samples);++i) {
        void *page=(char*)base+samples[i];
        size_t idx=vma_index((uintptr_t)page);
        assert(idx<vma_count && vmas[idx].phys==GOW_GUARD);
        assert(!direct_map(&page,98304,3,MAP_FIXED_FLAG,phys,PAGE));
        memset(page,99,98304);
        assert(!direct_unmap(page,98304));
    }
    // Every distinct tile in the two R63 fault traces, both initial upload
    // and subsequent unload/reload, must be protected from host allocations.
    for (size_t i=0;i<sizeof(r63_requests)/sizeof(*r63_requests);++i) {
        void *page=(char*)base+r63_requests[i].offset;
        size_t n=r63_requests[i].size;
        assert((uintptr_t)page>=guard_start && (uintptr_t)page+n<=guard_end);
        assert(!direct_map(&page,n,3,MAP_FIXED_FLAG,phys,PAGE));
        memset(page,0x63,n);
        assert(!direct_unmap(page,n));
        assert(mmap(page,n,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==MAP_FAILED && errno==EEXIST);
        assert(!direct_map(&page,n,3,MAP_FIXED_FLAG,phys,PAGE));
        assert(((unsigned char*)page)[n-1]==0x63);
        assert(!direct_unmap(page,n));
    }
    // Real trace includes 256 KiB consecutive pages, then a 96 KiB tail.
    // Preserve per-entry virtual query layout and data aliasing.
    BatchEntry run[7];
    void *first=(char*)base+0x23b9000000ULL;
    for (int i=0;i<7;i++) run[i]=(BatchEntry){.start=(char*)first+i*262144,
        .length=i==6?98304:262144,.offset=phys+i*262144,.prot=3};
    uint64_t saved=prt_batch_saved;
    assert(!batch_map2(run,7,&done,MAP_FIXED_FLAG) && done==7);
    assert(prt_batch_saved-saved==6);
    for (int i=0;i<7;i++) {
        VirtualQueryInfo q;
        assert(!virtual_query(run[i].start,0,&q,sizeof(q)) && q.start==(uintptr_t)run[i].start &&
               q.end==q.start+run[i].length && q.offset==run[i].offset);
        memset(run[i].start,i+1,run[i].length);
        assert(backing_base[run[i].offset+run[i].length-1]==i+1);
    }
    for(int i=0;i<7;i++) assert(!direct_unmap(run[i].start,run[i].length));
    printf("R63 batch: 7 host maps -> 1, guest entries unchanged\n");
    printf("R63 replay: %zu streaming tiles passed twice\n",sizeof(r63_requests)/sizeof(*r63_requests));
    int failed=0;
    for (size_t i=0;i<sizeof(requests)/sizeof(*requests);++i) {
        void *page=(char*)base+requests[i].offset;
        size_t n=requests[i].size;
        if (direct_map(&page,n,3,MAP_FIXED_FLAG,phys,PAGE)) { ++failed; continue; }
        assert((uintptr_t)page+n<=(1ULL<<39));
        memset(page,(int)i,n);
        assert(((unsigned char*)page)[n-1]==i);
        phys+=n;
    }
    printf("PRT failures: %d of 28\n",failed);
    assert(*(int*)fixed==42);
    return failed!=0;
}
