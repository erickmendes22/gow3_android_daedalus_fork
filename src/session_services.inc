#include "session_services.h"
#include "session_part.h"
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <time.h>
typedef struct SlotRecord {
    struct SlotRecord *next;
    void *addr;
    size_t size;
    int compare,fd;
    off_t offset,undo;
    unsigned char data[];
} SlotRecord;
struct SlotTxn {
    SlotRecord *saved,*candidate,**tail,*current;
    pthread_mutex_t *locks[4096];
    size_t held;
    int load;
    uint64_t saved_us,candidate_us;
};
static SlotTxn txn;
int slot_lock(SlotTxn *t,pthread_mutex_t *m) {
    if(t->held>=4096 || pthread_mutex_trylock(m)) return EBUSY;
    t->locks[t->held++]=m;
    return 0;
}
int slot_region(SlotTxn *t,void *p,size_t n,int compare) {
    if (!p || !n || n>(64u<<20)) return EINVAL;
    if(t->load) {
        SlotRecord *r=t->current;
        if(!r || r->addr!=p || r->size!=n || r->compare!=compare ||
           (compare && memcmp(r->data,p,n))) return ESTALE;
        t->current=r->next;
        return 0;
    }
    SlotRecord *r=calloc(1,sizeof(*r)+n);
    if(!r) return ENOMEM;
    r->addr=p; r->size=n; r->compare=compare; r->fd=-1;
    memcpy(r->data,p,n);
    *t->tail=r; t->tail=&r->next;
    return 0;
}
int slot_cursor(SlotTxn *t,int fd) {
    off_t pos=lseek(fd,0,SEEK_CUR);
    if(pos<0) return errno;
    if(t->load) {
        SlotRecord *r=t->current;
        if(!r || r->fd!=fd) return ESTALE;
        r->undo=pos;
        if(lseek(fd,r->offset,SEEK_SET)<0) return errno;
        t->current=r->next;
        return 0;
    }
    SlotRecord *r=calloc(1,sizeof(*r));
    if(!r) return ENOMEM;
    r->fd=fd; r->offset=pos;
    *t->tail=r; t->tail=&r->next;
    return 0;
}
static void slot_free(SlotRecord **list) {
    while(*list) { SlotRecord *r=*list; *list=r->next; free(r); }
}
static void slot_clear(void *p) { slot_free(&((SlotTxn*)p)->saved); }
static void slot_unlock(SlotTxn *t) {
    while(t->held) pthread_mutex_unlock(t->locks[--t->held]);
}
static void slot_cancel(void *p,int load) {
    SlotTxn *t=p;
    if(load) {
        for(SlotRecord *r=t->saved;r && r!=t->current;r=r->next)
            if(r->fd>=0 && lseek(r->fd,r->undo,SEEK_SET)<0) abort();
    } else slot_free(&t->candidate);
    slot_unlock(t);
}
extern uint64_t slot_clock(int,uint64_t);
extern void slot_audio_reset(void);
static void slot_commit(void *p,int load) {
    SlotTxn *t=p;
    if(load) {
        for(SlotRecord *r=t->saved;r;r=r->next)
            if(r->addr && !r->compare) memcpy(r->addr,r->data,r->size);
        slot_clock(1,t->saved_us);
        slot_audio_reset();
    } else {
        slot_clear(p); t->saved=t->candidate; t->candidate=NULL;
        t->saved_us=t->candidate_us;
    }
    slot_unlock(t);
}
static int slot_stage(void *p,int load) {
    SlotTxn *t=p;
    t->load=load; t->current=t->saved; t->tail=&t->candidate;
    t->candidate_us=slot_clock(0,0);
    #define PART(name) do { extern int slot_##name(SlotTxn*); int rc=slot_##name(t); if(rc){slot_cancel(p,load);return rc;} } while(0)
    PART(thread); PART(savedata); PART(audio); PART(sema); PART(evf); PART(file);
    #undef PART
    if(load && t->current) {slot_cancel(p,load); return ESTALE;}
    return 0;
}
int runtime_session_services(SessionPart *out) {
    *out=(SessionPart){&txn,slot_stage,slot_commit,slot_cancel,slot_clear};
    return 0;
}
