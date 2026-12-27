/* Single-session control, called by a non-guest control thread.
 * The global CPU rendezvous owns all changes to CPU images. The renderer
 * and services must be able to stage a complete load and commit without
 * failure. Never unlock the CPU with a half-loaded renderer. */
#include "session_part.h"
typedef struct {
    ImageSlot image;
    SessionPart services,graphics;
    int (*pool)(int,void*);
    void *pool_context;
    size_t module_budget;
} SessionCoordinator;
static int session_part_valid(const SessionPart *p) {
    return p->stage && p->commit && p->cancel && p->clear;
}
static int session_stopped(int load,void *arg) {
    SessionCoordinator *s=arg;
    if (!s || !s->pool || !session_part_valid(&s->graphics) ||
        !session_part_valid(&s->services)) return ENOTSUP;
    SessionPart *svc=&s->services, *gpu=&s->graphics;
    int r=svc->stage(svc->state,load);
    if (r) return r;
    r=gpu->stage(gpu->state,load);
    if (r) {
        svc->cancel(svc->state,load);
        return r;
    }
    r=session_image_op(&s->image,load,s->module_budget,s->pool,s->pool_context);
    if (r) {
        gpu->cancel(gpu->state,load);
        svc->cancel(svc->state,load);
        return r;
    }
    gpu->commit(gpu->state,load);
    svc->commit(svc->state,load);
    return 0;
}
