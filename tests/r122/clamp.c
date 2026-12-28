#define _GNU_SOURCE
#include "runtime_memory.c"
#include <assert.h>
#include <sched.h>

static Vma test_maps[4096];
static const uintptr_t test_base=0x1000000000ull;
static uintptr_t where(unsigned i) { return test_base+i*32768ull; }
static void test_initialize(void) {
    write_lock();
    vmas=test_maps;
    vma_count=4096;
    for(unsigned i=0;i<4096;i++)
        test_maps[i]=(Vma){where(i),where(i+1),KIND_DIRECT};
    write_unlock();
}
static uint64_t oracle(uintptr_t p,uint64_t n) {
    uintptr_t end=p;
    for(size_t i=0;i<vma_count && end-p<n;i++){
        if (test_maps[i].end<=end) continue;
        if (test_maps[i].start>end||test_maps[i].kind==KIND_RESERVED) break;
        end=test_maps[i].end;
    }
    return end-p<n ? end-p:n;
}
static pthread_barrier_t syncpoint;
static void* remap(void* unused) {
    for(int i=0;i<10000;i++) {
        pthread_barrier_wait(&syncpoint);
        write_lock();
        test_maps[1].kind=i%2?KIND_DIRECT:KIND_RESERVED;
        assert(runtime_memory_clamp(test_base,65536)==(i%2?65536:32768));
        write_unlock();
        pthread_barrier_wait(&syncpoint);
    }
    return NULL;
}
static void check(void) {
    test_initialize();
    pthread_t t;
    pthread_barrier_init(&syncpoint,0,2);
    assert(!pthread_create(&t,0,remap,0));
    for(int i=0;i<10000;i++) {
        pthread_barrier_wait(&syncpoint);
        pthread_barrier_wait(&syncpoint);
        assert(runtime_memory_clamp(test_base,65536)==(i%2?65536:32768));
    }
    pthread_join(t,0);
    pthread_barrier_destroy(&syncpoint);
    unsigned seed=122;
    for(int i=0;i<100000;i++){
        if (i%200==0) {
            write_lock();
            unsigned j=rand_r(&seed)%256;
            test_maps[j].kind=(i%400)?KIND_DIRECT:KIND_RESERVED;
            test_maps[j].end=where(j+1)-(rand_r(&seed)%2)*4096;
            write_unlock();
        }
        uintptr_t p=test_base+(rand_r(&seed)%(256*32768));
        uint64_t n=rand_r(&seed)%196608;
        if(i%100==1)n=0;
        assert(runtime_memory_clamp(p,n)==oracle(p,n));
    }
    assert(runtime_memory_clamp(where(4096),4096)==0);
    assert(runtime_memory_clamp(test_base-1,64)==0);
}
static uint64_t now_ns(void){
    struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
int main(int argc,char** argv){
    if(argc==1){check();return 0;}
    test_initialize();
    for(int mode=0;mode<5;mode++){
        unsigned seed=122;
        uintptr_t addr[8192];uint64_t len[8192];
        for(unsigned i=0;i<8192;i++){
            unsigned j=rand_r(&seed);
            unsigned set=mode==0?4:mode==1?64:mode==2?256:mode==3?4096:96;
            addr[i]=where(j%set)+(j>>16)%4096;
            len[i]=mode==4?96000:512;
        }
        for(int k=0;k<64;k++){
            uint64_t sum=0;
            if(k==0){write_lock();write_unlock();}
            uint64_t t=now_ns();
            for(unsigned i=0;i<8192;i++)sum+=runtime_memory_clamp(addr[i],len[i]);
            t=now_ns()-t;
            printf("%d,%d,%lu,%lu\n",mode,k,(unsigned long)t,(unsigned long)sum);
        }
    }
}
