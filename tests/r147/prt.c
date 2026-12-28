// Linux host, separate process. No game or Android dependencies.
#include "../../src/runtime_memory.c"
#include <assert.h>
int main(void) {
    uintptr_t off, bytes, count=0, missed=0;
    runtime_memory_reserve();
    assert(runtime_memory_prt_ready());
    void *base=NULL;
    assert(!place(&base,GOW_PRT_SIZE,0,0,65536,KIND_RESERVED,0,0));
    assert(!pool());
    void *boot=(void*)GOW_FIXED_START;
    assert(!place(&boot,65536,3,MAP_FIXED_FLAG,0,KIND_DIRECT,0,0));
    assert((uintptr_t)boot+65536<=(uintptr_t)base);
    for (size_t i=0;i<vma_count;i++) {
        assert(vmas[i].start<vmas[i].end);
        if (i) assert(vmas[i-1].end<=vmas[i].start);
    }
    *(volatile unsigned char*)boot=91;
    while (scanf("%" SCNxPTR " %" SCNuPTR,&off,&bytes)==2) {
        ++count;
        assert(off<GOW_PRT_SIZE && bytes && bytes<=GOW_PRT_SIZE-off && bytes<=262144 && !(off%PAGE) && !(bytes%PAGE));
        uintptr_t at=(uintptr_t)base+off;
        // Simulate a competing mapping after JIT/driver startup.
        void *foreign=mmap((void*)at,bytes,PROT_READ|PROT_WRITE,
            MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
        if (foreign==(void*)at) {
            *(volatile char*)foreign=42;
            void *guest=foreign;
            assert(place(&guest,bytes,3,MAP_FIXED_FLAG,0,KIND_DIRECT,0,65536)==NO_MEMORY);
            assert(*(volatile char*)foreign==42);
            assert(!munmap(foreign,bytes));
            ++missed;
            continue;
        }
        assert(foreign==MAP_FAILED && errno==EEXIST);
        assert(at>=guard_start && at+bytes<=guard_end);
        void *p=(void*)at;
        for(int pass=0;pass<2;pass++){
            assert(!place(&p,bytes,3,MAP_FIXED_FLAG,0,KIND_DIRECT,0,65536));
            ((volatile unsigned char*)p)[bytes-1]=37;
            assert(!unmap_locked(at,bytes,0));
        }
        assert(*(volatile unsigned char*)boot==91);
    }
    printf("requests=%zu outside=%zu\n",count,missed);
    return !count || missed!=0;
}
