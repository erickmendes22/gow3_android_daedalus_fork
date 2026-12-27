#define _GNU_SOURCE
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include <pthread.h>
#include <poll.h>
typedef struct { uint64_t address,size,flags; } Segment;
#include "../src/session_runtime.inc"
/* Test doubles for the two platform-specific providers, with the real
 * command parser, image transaction and memory pool. */
static unsigned char *mem;
static int reg=13,saved;
int guest_session_stop(int load,size_t cap,unsigned ms,int (*stage)(int,void*),void* state) {
    assert(cap && ms);
    static int attempts;
    if(!load && ++attempts<3) return attempts==1?ETIMEDOUT:EBUSY;
    int r=stage(load,state);
    if (!r) {
        if(load) reg=saved;
        else saved=reg;
    }
    return r;
}
int guest_session_erase_cpu(void) { saved=0; return 0; }
typedef struct {int live,copy;} Device;
static int stage(void *p,int load) { (void)p; (void)load; return 0; }
static void commit(void *p,int load) { Device *d=p; if (load) d->live=d->copy; else d->copy=d->live; }
static void cancel(void *p,int load) { (void)p; (void)load; }
static void clear(void *p) { ((Device*)p)->copy=0; }
static int input[2],output[2];
static void exchange(const char* cmd,const char *reply) {
    if(cmd) assert(write(input[1],cmd,strlen(cmd))==(ssize_t)strlen(cmd));
    struct pollfd fd={output[0],POLLIN,0};
    assert(poll(&fd,1,2000)==1);
    char ack[80]={0};
    assert(read(output[0],ack,sizeof(ack)-1)>0);
    assert(!strcmp(ack,reply));
}
#include "../src/runtime_memory.c"
int main(void) {
    int64_t phys;
    void *p=(void*)USER_MIN;
    assert(!direct_allocate(0,POOL_SIZE,PAGE,PAGE,0,&phys));
    assert(!direct_map(&p,PAGE,3,MAP_FIXED_FLAG,phys,PAGE));
    mem=p; *mem=22;
    unsigned char module[16]={1};
    Segment layout={0,sizeof(module),6};
    Device timers={11,0},render={42,0};
    SessionPart svc={&timers,stage,commit,cancel,clear},gpu={&render,stage,commit,cancel,clear};
    assert(session_begin(module,sizeof(module),&layout,1,svc,(SessionPart){0})==ENOTSUP);
    fflush(stdout);
    assert(pipe(input)==0 && pipe(output)==0);
    assert(dup2(input[0],0)==0 && dup2(output[1],1)==1);
    assert(!session_begin(module,sizeof(module),&layout,1,svc,gpu));
    exchange(NULL,"GOW.SLOT READY\n");
    exchange("GOW.SLOT 1 S\n","GOW.SLOT 1 0 1\n");
    timers.live=render.live=module[0]=*mem=reg=88;
    exchange("GOW.SLOT 2 L\n","GOW.SLOT 2 0 1\n");
    assert(timers.live==11 && render.live==42 && module[0]==1 && *mem==22 && reg==13);
    exchange("GOW.SLOT 3 D\n","GOW.SLOT 3 0 0\n");
    exchange("GOW.SLOT 4 L\n","GOW.SLOT 4 2 0\n");
    fprintf(stderr,"PASS: private control pipe + module + actual pool, simulated devices\n");
}
