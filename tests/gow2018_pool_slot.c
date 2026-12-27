#include "../src/runtime_memory.c"
static int fail_after=-1;
static void *test_map(void *a,size_t len,int prot,int flags,int fd,off_t off) {
    if ((flags&MAP_FIXED) && fail_after>=0 && !fail_after--) {
        errno=ENOMEM;
        return MAP_FAILED;
    }
    return mmap(a,len,prot,flags,fd,off);
}
#define mmap test_map
#include "../src/runtime_pool_slot.inc"
#undef mmap
#include <assert.h>
static void gpu_busy(uintptr_t a,uint64_t n) { (void)a; (void)n; }
int main(void) {
    const uint64_t cap=8ULL<<20;
    int64_t phys=0;
    void *a=(void*)USER_MIN,*b=(void*)(USER_MIN+8*PAGE),*c=(void*)(USER_MIN+16*PAGE);
    assert(!direct_allocate(0,POOL_SIZE,4*PAGE,PAGE,0,&phys));
    assert(!direct_map(&a,4*PAGE,3,MAP_FIXED_FLAG,phys,PAGE));
    assert(!direct_map(&b,PAGE,3,MAP_FIXED_FLAG,phys,PAGE));
    assert(!map_flexible(&c,PAGE,3,MAP_FIXED_FLAG));
    unsigned char *x=a,*y=b,*z=c;
    x[0]=81; z[PAGE-1]=99;
    assert(y[0]==81 && !x[3*PAGE]);
    assert(load_stopped_pool(cap)==ENOENT);
    assert(save_stopped_pool(cap)==0);
    assert(pwrite(ram_slot->image,"x",1,phys)==-1 && errno==EPERM);
    for (int i=0;i<32;i++) {
        y[0]=12; z[PAGE-1]=19; x[3*PAGE]=77;
        assert(save_stopped_pool(0)==ENOSPC);
        assert(load_stopped_pool(0)==ENOSPC && x[0]==12);
        hook_invalidate=gpu_busy;
        assert(load_stopped_pool(cap)==EBUSY && save_stopped_pool(cap)==EBUSY);
        hook_invalidate=NULL;
        assert(load_stopped_pool(cap)==0);
        assert(x[0]==81 && y[0]==81 && !x[3*PAGE] && z[PAGE-1]==99);
        x[0]=7; assert(y[0]==7 && backing_base[phys]==7);
    }
    assert(!save_stopped_pool(cap));
    x[0]=1; assert(!load_stopped_pool(cap) && y[0]==7);
    for (int i=0;i<3;i++) {
        x[0]=37; z[PAGE-1]=13;
        fail_after=i;
        assert(load_stopped_pool(cap)==ENOMEM);
        assert(x[0]==37 && y[0]==37 && z[PAGE-1]==13 && backing_base[phys]==37);
        assert(!load_stopped_pool(cap) && x[0]==7 && z[PAGE-1]==99);
    }
    assert(!direct_unmap(b,PAGE));
    x[0]=58;
    assert(load_stopped_pool(cap)==ESTALE && x[0]==58);
    delete_pool_slot(); delete_pool_slot();
    assert(load_stopped_pool(cap)==ENOENT);
    puts("PASS: isolated physical pool only, 32 reloads, aliases, flexible memory, sparse zeroes, replacement and rejection");
}
