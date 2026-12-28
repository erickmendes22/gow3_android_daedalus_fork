#define main clamp_selftest
#include "clamp.c"
#undef main
// Input is a sequence of synthetic VMA ordinals per measured workload.
int main(void) {
    test_initialize();
    unsigned frame,n;
    static unsigned indices[100000];
    while(scanf("%u%u",&frame,&n)==2){
        assert(n>0 && n<=100000);
        for(unsigned i=0;i<n;++i)assert(scanf("%u",&indices[i])==1);
        for(unsigned scenario=0;scenario<4;scenario++){
            static const unsigned sets[]={4,64,256,4096};
            uintptr_t queries[100000];
            for(unsigned i=0;i<n;++i)
                queries[i]=where(indices[i]%sets[scenario])+128;
            write_lock();write_unlock();
            for(unsigned rep=0;rep<40;++rep){
                uint64_t sum=0,t=now_ns();
                for(unsigned i=0;i<n;i++)sum+=runtime_memory_clamp(queries[i],512);
                t=now_ns()-t;
                assert(sum==n*512ull);
                printf("%u,%u,%u,%u,%lu\n",frame,n,sets[scenario],rep,(unsigned long)t);
            }
        }
    }
}
