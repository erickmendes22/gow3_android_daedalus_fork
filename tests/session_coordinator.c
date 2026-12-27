#include <assert.h>
#include <stdint.h>
typedef struct { uint64_t address,size,flags; } Segment;
#include "../src/session_image.inc"
#include "../src/session_coordinator.inc"
typedef struct { int live, saved, staged, busy, reject; } Part;
static int stage(void *ctx,int load) {
    Part *p=ctx;
    if (p->reject) return EBUSY;
    assert(!p->busy);
    p->busy=1;
    p->staged=load?p->saved:p->live;
    return 0;
}
static void commit(void *ctx,int load) {
    Part *p=ctx;
    assert(p->busy);
    if (load) p->live=p->staged; else p->saved=p->staged;
    p->busy=0;
}
static void cancel(void *ctx,int load) {
    (void)load;
    Part *p=ctx;
    assert(p->busy); p->busy=0;
}
static void clear(void *ctx){ ((Part*)ctx)->saved=0; }
static int pool(int load,void *ctx) {
    (void)load;
    return *(int*)ctx;
}
int main(void) {
    unsigned char seg[8]={9};
    Segment layout={0,8,6};
    Part svc={.live=10},gpu={.live=11};
    int fault=0;
    SessionCoordinator c={{NULL,seg,sizeof(seg),1,&layout},
        {&svc,stage,commit,cancel,clear},{&gpu,stage,commit,cancel,clear},
        pool,&fault,8};
    assert(!session_stopped(0,&c));
    seg[0]=12; svc.live=13; gpu.live=14;
    for(int i=0;i<=1;++i) {
        fault=ENOMEM;
        assert(session_stopped(i,&c)==ENOMEM);
        fault=0; gpu.reject=1;
        assert(session_stopped(i,&c)==EBUSY);
        gpu.reject=0; svc.reject=1;
        assert(session_stopped(i,&c)==EBUSY);
        svc.reject=0;
        assert(!svc.busy && !gpu.busy && svc.live==13 && gpu.live==14 && seg[0]==12);
    }
    assert(!session_stopped(1,&c));
    assert(seg[0]==9 && svc.live==10 && gpu.live==11);
    c.graphics.stage=NULL;
    assert(session_stopped(1,&c)==ENOTSUP);
    session_image_delete(&c.image);
}
