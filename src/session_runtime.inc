/* Controller lives in the probe. Never run blocking requests on GPU/guest threads. */
#include <pthread.h>
#include "session_image.inc"
#include "session_coordinator.inc"
#include "session_channel.inc"
extern int guest_session_stop(int,size_t,unsigned,int (*)(int,void*),void*);
extern int guest_session_erase_cpu(void);
extern int runtime_session_pool(int,void*);
extern void runtime_session_drop_pool(void);
static int session_change(int load,void* state) {
    // Release the whole group between attempts so a guest thread waiting
    // for another worker can make progress. Never continue a partial load.
    static const unsigned windows[]={80,140,240,400};
    int rc=0;
    for(unsigned i=0;i<sizeof(windows)/sizeof(windows[0]);i++) {
        if(i) usleep(32000+i*11000);
        rc=guest_session_stop(load,128U<<20,windows[i],session_stopped,state);
        fprintf(stderr,"GOW97 state %s attempt=%u rc=%d\n",load?"load":"save",i+1,rc);
        if(rc!=ETIMEDOUT && rc!=EBUSY) break;
    }
    return rc;
}
static int session_clear(void* state) {
    SessionCoordinator *c=state;
    int r=guest_session_erase_cpu();
    if(r) return r;
    session_image_delete(&c->image);
    runtime_session_drop_pool();
    c->graphics.clear(c->graphics.state);
    c->services.clear(c->services.state);
    return 0;
}
static void *session_loop(void *owned) {
    SessionChannel channel={session_change,session_clear,owned};
    session_channel(channel,STDIN_FILENO,stdout);
    session_clear(owned);
    free(owned);
    return NULL;
}
static int session_begin(unsigned char *base,size_t size,Segment *map,size_t count,
                         SessionPart services,SessionPart renderer) {
    if (!session_part_valid(&services) || !session_part_valid(&renderer)) return ENOTSUP;
    SessionCoordinator *s=calloc(1,sizeof(*s));
    if(!s) return ENOMEM;
    *s=(SessionCoordinator){{NULL,base,size,count,map},services,renderer,
                            runtime_session_pool,NULL,512U<<20};
    pthread_t control;
    int rc=pthread_create(&control,NULL,session_loop,s);
    if (rc) free(s);
    else pthread_detach(control);
    return rc;
}
