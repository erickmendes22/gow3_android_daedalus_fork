// Exercise competing host ranges in separate processes, never replacing a live mapping.
#include "../../src/runtime_memory.c"
#include <assert.h>
int main(int argc, char** argv) {
    assert(argc==2);
    const uintptr_t at=strtoull(argv[1],NULL,16);
    unsigned char *live=mmap((void*)at,PAGE,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    assert(live==(void*)at);
    *live=87;
    runtime_memory_reserve();
    if (at==GOW_FIXED_START || at==0x5000000000ULL) {
        assert(!runtime_memory_prt_ready() && !fixed_owned);
    } else {
        assert(runtime_memory_prt_ready());
        void* base=NULL;
        assert(!place(&base,GOW_PRT_SIZE,0,0,65536,KIND_RESERVED,0,0));
        assert(guard_start<=(uintptr_t)base+GOW_PRT_REQUIRED_LO);
        assert(guard_end>=(uintptr_t)base+GOW_PRT_REQUIRED_HI);
        assert(at<guard_start || at>=guard_end);
        assert(guard_end<=0x8000000000ULL);
        if(at>(uintptr_t)base && at<guard_start) {
            void *guest=live;
            assert(!pool());
            assert(place(&guest,PAGE,3,MAP_FIXED_FLAG,0,KIND_DIRECT,0,0)==NO_MEMORY);
        }
    }
    assert(*live==87);
}
