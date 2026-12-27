/* Mutable program and module segments in a stopped session. Does not
 * dereference or persist pointers from a file. Never restore code. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef struct {
    unsigned char *base;
    uint64_t length,count;
    Segment ranges[64];
    unsigned char data[];
} SessionImage;
typedef struct {
    SessionImage *saved;
    unsigned char *base;
    uint64_t size,count;
    const Segment *segments;
} ImageSlot;
static void session_image_delete(ImageSlot *slot) {
    free(slot->saved);
    slot->saved=NULL;
}
/* Execute the next part of the transaction only after staging all the
 * potentially failing work. The caller must hold a global writer barrier. */
static int session_image_op(ImageSlot *slot,int load,size_t budget,
                            int (*next)(int,void*),void *arg) {
    if (!slot || !next || !slot->base || !slot->size || !slot->segments ||
        !slot->count || slot->count>64) return EINVAL;
    if (load && !slot->saved) return ENOENT;
    uint64_t n=0;
    for (size_t i=0;i<slot->count;i++) {
        Segment s=slot->segments[i];
        if (s.flags>7 || s.address>slot->size || s.size>slot->size-s.address) return EINVAL;
        if (!(s.flags&2)) continue;
        if (s.flags!=6) return ENOTSUP;
        if (s.size>budget-n) return ENOSPC;
        n+=s.size;
    }
    if (!n || n>SIZE_MAX-sizeof(SessionImage)) return EOVERFLOW;
    size_t table=slot->count*sizeof(Segment);
    SessionImage *p=slot->saved;
    if (load) {
        if (p->base!=slot->base || p->length!=slot->size || p->count!=slot->count ||
            memcmp(slot->segments,p->ranges,table)) return ESTALE;
    } else {
        p=malloc(sizeof(*p)+n);
        if (!p) return ENOMEM;
        p->base=slot->base; p->length=slot->size; p->count=slot->count;
        memcpy(p->ranges,slot->segments,table);
    }
    if (load) {
        int r=next(1,arg);
        if (r) return r;
    }
    unsigned char *pos=p->data;
    for (size_t i=0;i<p->count;i++) {
        Segment s=p->ranges[i];
        if (s.flags!=6) continue;
        if (load) memcpy(p->base+s.address,pos,s.size);
        else memcpy(pos,p->base+s.address,s.size);
        pos+=s.size;
    }
    if (!load) {
        int r=next(0,arg);
        if (r) { free(p); return r; }
        session_image_delete(slot);
        slot->saved=p;
    }
    return 0;
}
